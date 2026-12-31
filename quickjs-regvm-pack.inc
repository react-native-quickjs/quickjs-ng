/*
 * The packed file form of register bytecode, included by quickjs.c.
 *
 * Only the file differs: a function is decoded into the same memory as from the plain form, when it is first called. Everything that describes
 * a function is a sequence of symbols under canonical prefix codes, one table lookup each. The code of a symbol depends on its class and, for
 * some classes, on a context such as the opcode it belongs to. The writer counts all symbols of the file and gives a context a table of its own
 * only where that saves more than the table takes, in the file and in the reader's cache; a symbol that is rare in its context is escaped to
 * the table of the class. What makes reading fast is few symbols and small tables, more than short codes.
 *
 * Instructions. A template is an instruction without the operands that vary freely: the opcode, the registers, each by its number or by its
 * distance from the base, small immediates, slots, and whether it has a source position; of ROP_put_field2/3, whether each store has one. The
 * base is the register that is the first operand of the last instruction before that begins with one: what an instruction reads was usually just written nearby. A template that would be rare
 * leaves a register or two open. A phrase is one template or a sequence of them, and the instruction stream is phrases, each followed by the
 * operands its templates leave open: such registers, atoms, constants, 32-bit numbers, branches, columns. The dictionary of templates and
 * phrases belongs to the file. An instruction whose template is not in it is written operand by operand after PK_PH_ESC.
 *
 * The reader makes a PkUnit of each phrase, whose instructions it can write at once whatever their number: it is made when first used, as a
 * program that starts uses a small part of the dictionary.
 *
 * Text is written by pieces of up to eight bytes, which are in the file, too, each as the two that it is joined from.
 *
 * Payload, after the version and the checksum:
 *   leb PK_MARK
 *   leb twice the atom count, plus one if there are source positions; leb count of hot atoms, pieces of text, tables, function shapes,
 *     templates, phrases; leb byte length of the hot atoms, pieces and tables, which follow
 *     (a table: the key less the last one's, the number of symbols, sixteen times the bits of the list plus the longest code, the list)
 *   leb byte length of each group of the dictionary, groups: PK_SHAPES function shapes each, then PK_UNITS templates or phrases each
 *   leb byte length of each group of PK_GROUP atoms, groups
 *   the object, as in the plain form, with BC_TAG_REGVM_PACKED for its outermost function
 *   PK_PADDING bytes, so that the reader can load eight bytes from any place
 *   four bytes for each BC_BLOCK_SIZE bytes from the version on: their checksum. The one at the start of the file is that of these
 *
 * Outermost function: BC_TAG_REGVM_PACKED, leb number of atoms written before it, the function.
 * Function: head symbols, leb (in 8-bit steps) byte length of the body, padding to a byte: the head; the bodies follow the last head of the
 * functions in one constant pool.
 * Body: variables, kinds of the constants, instructions, literal templates, padding to a byte; the constants that are objects, in the plain
 * form; the functions among the constants; the instructions' source positions, padded to a byte, their last byte first. So they are found from
 * the body's end: with a lazy source they are read when a stack trace first asks for one (js_read_positions).
 *
 * A function's shape is its flags and small counts together; it is one symbol, too, if more than one function has it.
 *
 * Derived, not stored: the number of a new atom (atoms are numbered as they are first written), a new inline-cache site, a new constant, the
 * name of a closure variable (its origin's in the enclosing function). Branches count instructions.
 */

#define PK_MAX_BITS   11          /* of the tables of the phrases and of text; PK_BITS for the others, PK_CTX_BITS for one context's */
#define PK_BITS       10
#define PK_CTX_BITS   9
#define PK_SYM_BITS   13
#define PK_MAX_SYM    (1 << PK_SYM_BITS)
#define PK_ESC        (PK_MAX_SYM - 1) /* a symbol without a code: under the class's table, or PK_SYM_BITS raw bits after that one's own */
#define PK_PH_ESC     (PK_MAX_SYM - 2) /* an instruction written operand by operand */
#define PK_MAX_PHRASE (PK_MAX_SYM - 2)
#define PK_ENTRY_ESC  4095        /* PK_ESC as the reader's tables have it: all classes but the phrases have less symbols */
#define PK_SHAPE_ESC  4094        /* a function's shape written count by count */
#define PK_PHRASE_LEN 8           /* templates of one phrase */
#define PK_GROUP      16
#define PK_SHAPES     4
#define PK_UNITS      4           /* few: what a program uses first is all over the dictionary */
#define PK_DICT_GROUPS(n_shape, n_unit) (((n_shape) + PK_SHAPES - 1) / PK_SHAPES + ((n_unit) + PK_UNITS - 1) / PK_UNITS)
#define PK_PADDING    8
#define PK_FORM_N     9           /* operands of a template */
#define PK_MAX_LEN    30          /* bytes of an instruction with one: the places in a phrase have to fit in a byte */
#define PK_RECENT     32          /* a power of two */
#define PK_MAX_HOT    600
#define PK_MAX_CODES  700         /* symbols with a code in one table, but PK_CTX_CODES in one context's and PK_BIG_CODES in the two large ones */
#define PK_CTX_CODES  400
#define PK_BIG_CODES  1200
#define PK_MAX_TEXT   640         /* pieces of text besides the single bytes: PK_CHAR */
#define PK_TEXT_BITS  10
#define PK_PHRASE_SIZE 100        /* bytes of a phrase's instructions: PkUnit has four bits for its pieces and its sites */
#define PK_SLOTS      1024
#define PK_MAX_SLOT   0x7ff0      /* a slot of a template: PkNeed has 15 bits and room for two more */

/* symbol classes */
enum {
    PK_PH, PK_OP, PK_REG, PK_SLOT, PK_KIND, PK_IMM8, PK_IMM32, PK_CONST, PK_SITE, PK_REGN, PK_BRANCH, PK_POS, PK_LINE, PK_COL, PK_ATOM,
    PK_ATOMINT, PK_HEAD, PK_VFLAG, PK_VREF, PK_CFLAG, PK_CIDX, PK_CKIND, PK_ATYPE, PK_ALEN, PK_CHAR, PK_DOP, PK_DLEN, PK_SHAPE,
    PK_CLASSES,
    /* writer only: not symbols */
    PK_T_BODY = 0x80, PK_T_END, PK_T_ALIGN, PK_T_BYTES, PK_T_INS, PK_T_HEAD, PK_T_BACK,
};

/* the size of each class's first context; operand classes share one context, the operand's slot */
static const uint16_t pk_ctx_size[PK_CLASSES] = {
    [PK_PH] = 1, [PK_OP] = 1, [PK_REG] = PK_SLOTS, [PK_SLOT] = PK_SLOTS, [PK_KIND] = PK_SLOTS, [PK_IMM8] = PK_SLOTS, [PK_IMM32] = PK_SLOTS,
    [PK_CONST] = PK_SLOTS, [PK_SITE] = PK_SLOTS, [PK_REGN] = 1, [PK_BRANCH] = 256, [PK_POS] = 256, [PK_LINE] = 1, [PK_COL] = 256, [PK_ATOM] = 256,
    [PK_ATOMINT] = 1, [PK_HEAD] = 32, [PK_VFLAG] = 2, [PK_VREF] = 1, [PK_CFLAG] = 1, [PK_CIDX] = 8, [PK_CKIND] = 1, [PK_ATYPE] = 1,
    [PK_ALEN] = 1, [PK_CHAR] = 1, [PK_DOP] = 1, [PK_DLEN] = 1, [PK_SHAPE] = 1,
};
#define PK_IS_OPERAND(cls) ((cls) >= PK_REG && (cls) <= PK_SITE)

/* first contexts of PK_ATOM that are not an opcode (ROP_COUNT is below them) */
enum { PK_A_TEMPLATE = 251, PK_A_VAR, PK_A_FUNC, PK_A_CLOSURE, PK_A_FILE };
/* symbols of PK_ATOM: new, one of the recent ones, a tagged integer, any other by number, a hot one */
enum { PK_A_NEW = 0, PK_A_RECENT = 1, PK_A_INT = PK_A_RECENT + PK_RECENT, PK_A_RAW, PK_A_HOT };
/* symbols of PK_REG: the distance from the base, from -PK_R_NEAR to PK_R_NEAR; then the numbers below PK_R_LOW; any other (PK_REGN follows); in a template
   also one that is open, whose symbol follows the phrase */
enum { PK_R_NEAR = 8, PK_R_LOW = 16, PK_R_NUMBER = 2 * PK_R_NEAR + 1, PK_R_OTHER = PK_R_NUMBER + PK_R_LOW, PK_R_OPEN };
/* A function's shape, and the first contexts of PK_HEAD for its members and for what a function has besides. */
enum {
    PK_H_FLAGS, PK_H_ARGS, PK_H_VARS, PK_H_DEFARGS, PK_H_VREFS, PK_H_CPOOL, PK_H_VARAREA, PK_H_CTL, PK_H_FILE, PK_H_SITES, PK_H_OBJATOMS,
    PK_H_TEMPLATES,
    PK_SHAPE_N,
    PK_H_CLOSURES = PK_SHAPE_N, PK_H_REGS, PK_H_LEN, PK_H_PROPS, PK_H_SUBATOMS, PK_H_LINE, PK_H_COL, PK_H_SCOPE, PK_H_SCOPENEXT,
};
#define PK_F_STRICT 1  /* above the plain form's flags */
#define PK_F_SCOPES 2
#define PK_FLAG_BITS 12

/* A number as a symbol: -8..15 are symbols of their own, any other is its bit length and sign, and the bits below the top one follow. */
#define PK_N_MIN (-8)
#define PK_N_MAX 15
#define PK_N_BIG (PK_N_MAX - PK_N_MIN + 1)

/* What the decoder and the encoder need of an opcode's operand format. */
typedef struct PkOp {
    uint8_t n;                    /* operands; 0xff: no such opcode */
    uint8_t len;                  /* of the instruction in memory */
    uint8_t narrow;
    uint8_t check;                /* names a local, argument or closure slot */
    uint8_t args;                 /* regvm_op_writes_args */
    uint8_t unobserved;
    uint8_t odd;                  /* has no template: see pk_op_init */
    uint8_t n_pos;                /* source positions it can have */
    uint8_t dst;                  /* its first operand is a register */
    uint8_t light_unsafe;
    uint16_t slot;                /* of its first operand; the others follow */
    char kind[10];
    uint8_t size[10];
} PkOp;

static void pk_op_init(PkOp *tab)
{
    static const int32_t zero[10];
    JSFunctionBytecode *none;
    int op, m, slot = 0;
    uint64_t mem[(sizeof(*none) + 7) / 8];

    memset(mem, 0, sizeof(mem));
    none = (JSFunctionBytecode *)mem; /* a function without any slot */
    for (op = 0; op < 256; op++) {
        PkOp *o = &tab[op];
        const char *fmt = op > 0 && op < ROP_COUNT ? regvm_rop_fmt[op] : NULL;

        memset(o, 0, sizeof(*o));
        if (!fmt || strlen(fmt) > countof(o->kind)) {
            o->n = 0xff;
            continue;
        }
        o->narrow = regvm_rop_narrow((uint16_t)op) != 0;
        o->slot = slot;
        o->len = 1;
        for (m = 0; fmt[m]; m++) {
            o->kind[m] = fmt[m];
            switch (fmt[m]) {
            case 'r': o->size[m] = o->narrow ? 1 : 2; break;
            case 't': o->size[m] = o->narrow ? 1 : 4; break;
            case 'i': case 'b': o->size[m] = 1; break;
            case 'u': case 's': o->size[m] = 2; break;
            default: o->size[m] = 4; break;
            }
            o->len += o->size[m];
        }
        o->n = m;
        o->dst = o->n > 0 && o->kind[0] == 'r';
#if QJS_REGVM_RECORD
        o->light_unsafe = regvm_op_light_unsafe(op);
#endif
        /* the limits of PkForm and PkUnit */
        o->odd = o->len > PK_MAX_LEN || o->n > PK_FORM_N;
        o->check = !regvm_slot_operands_ok(none, op, zero) || regvm_var_slot_hi(op, zero) >= 0;
        o->args = regvm_op_writes_args(op) || op == ROP_make_local_ref || op == ROP_special_object;
        o->unobserved = regvm_rop_unobserved(op);
        o->n_pos = o->unobserved ? 0 : op == ROP_put_field2 ? 2 : op == ROP_put_field3 ? 3 : 1;
        slot += m;
    }
    assert(slot <= PK_SLOTS);
}

/* the tables of a class start at pk_base(cls) in the first-context array */
static int pk_ctx_bases(uint16_t *base)
{
    int cls, n = 0;

    base[PK_REG] = n;
    n += PK_SLOTS;
    for (cls = 0; cls < PK_CLASSES; cls++) {
        if (PK_IS_OPERAND(cls)) {
            base[cls] = base[PK_REG];
        } else {
            base[cls] = n;
            n += pk_ctx_size[cls];
        }
    }
    return n;
}

/* Where in an instruction its position `i` is. A symbol of PK_POS has two bits for each position, the first lowest: 0 no position, 1 one on
   the same line as the last, 2 one on another. */
static inline int pk_pos_offset(int i)
{
    return i ? REGVM_PUT_RUN_OFFSET(i) : 0;
}

/* Whether `sym` can be PK_POS of an instruction with `n` positions. */
static inline bool pk_pos_ok(int sym, int n)
{
    return sym < 1 << (2 * n) && !(sym & sym >> 1 & 0x15);
}

/* Table keys: of a class, and of one context of it. */
#define PK_KEY0(cls) ((uint32_t)(cls) << 24)
#define PK_KEY1(cls, c1) ((1u << 30) | (uint32_t)(cls) << 24 | (uint32_t)(c1))
#define PK_KEY_CLASS(key) (((key) >> 24) & 0x3f)

static int pk_table_bits(uint32_t key)
{
    return key >> 30 ? PK_CTX_BITS : key == PK_KEY0(PK_PH) || key == PK_KEY0(PK_CHAR) ? PK_MAX_BITS : PK_BITS;
}

static int pk_table_codes(uint32_t key)
{
    return key >> 30 ? PK_CTX_CODES : key == PK_KEY0(PK_PH) || key == PK_KEY0(PK_CHAR) ? PK_BIG_CODES : PK_MAX_CODES;
}

/* bits of an atom written by its number */
static int pk_atom_bits(uint32_t n_atoms)
{
    return 32 - clz32(JS_ATOM_END + n_atoms);
}

/* the name a closure variable has in the function around it, or JS_ATOM_NULL */
static JSAtom pk_origin_name(const JSFunctionBytecode *parent, int type, int idx)
{
    if (!parent)
        return JS_ATOM_NULL;
    if (type == JS_CLOSURE_LOCAL || type == JS_CLOSURE_ARG) {
        int i = type == JS_CLOSURE_ARG ? idx : parent->arg_count + idx;
        if (idx < 0 || !parent->vardefs || i >= parent->arg_count + parent->var_count)
            return JS_ATOM_NULL;
        return parent->vardefs[i].var_name;
    }
    if (idx < 0 || idx >= parent->closure_var_count)
        return JS_ATOM_NULL;
    return parent->closure_var[idx].var_name;
}

/* Whether the body names a variable in every case: a TDZ error, a closure's own name or a lookup by a well-known name can ask for it. */
static bool pk_keeps_name(const JSVarDef *vd)
{
    return vd->is_lexical || vd->is_captured || (vd->var_name < JS_ATOM_END && vd->var_name != JS_ATOM_NULL);
}

/* Canonical codes, sent from their low bit: the bit-reversed code of every symbol, from the lengths. */
static void pk_make_codes(const uint8_t *len, int n, uint16_t *code)
{
    int count[PK_MAX_BITS + 2] = { 0 }, next[PK_MAX_BITS + 2], i, k, c = 0;

    for (i = 0; i < n; i++)
        count[len[i]]++;
    count[0] = 0;
    for (k = 1; k <= PK_MAX_BITS; k++) {
        c = (c + count[k - 1]) << 1;
        next[k] = c;
    }
    for (i = 0; i < n; i++) {
        int v = len[i] ? next[len[i]]++ : 0, r = 0;
        for (k = 0; k < len[i]; k++)
            r |= ((v >> k) & 1) << (len[i] - 1 - k);
        code[i] = r;
    }
}

/*---------------------------------------------------------------- writer */

typedef struct PkTok {
    uint32_t k1;                  /* the context's key, 0: none */
    uint32_t raw;
    uint16_t sym;
    uint8_t cls;
    uint8_t nraw;
    uint8_t part;                 /* of an instruction's template: written only when that has no phrase */
} PkTok;

/* The parts of an instruction's template: the registers' symbols, then its other fixed operands, then PK_POS. */
typedef struct PkTpl {
    uint8_t op, n;                /* PK_TPL_SHAPE: a function's shape, by the numbers of PK_HEAD's contexts */
    uint16_t v[12];
    uint32_t count;
    int id;                       /* its number in the dictionary, or -1 */
    int next;                     /* in the hash chain */
} PkTpl;

/* a sequence of templates, joined from two phrases */
typedef struct PkPhrase {
    int a, b;                     /* a template has none: -1 */
    int len, count, id;
    int size;                     /* bytes of its instructions */
    bool ends_open;               /* the last one's first operand is a register that is not known, so nothing can be written by its distance */
} PkPhrase;

#define PK_TPL_HASH 8192
#define PK_TPL_SHAPE 255

typedef struct PkCode {
    uint32_t key;
    uint32_t first;               /* in PkWriter.sym/len/code */
    int n;
} PkCode;

typedef struct PkWriter {
    PkTok *tok;
    int n_tok, size_tok;
    bool error;
    int line, col;                /* of the last function written */
    JSAtom file;
    PkOp op[256];
    uint32_t *hot;                /* atom numbers, sorted */
    int n_hot;
    /* the tables, ordered by key */
    PkCode *tab;
    int n_tab, size_tab;
    uint16_t *sym;
    uint16_t *code;
    uint8_t *len;
    int n_sym, size_sym;
    /* all templates; then the dictionary's: `order` lists them and `phrase` begins with them */
    PkTpl *tpl;
    int n_tpl, size_tpl;
    int tpl_hash[PK_TPL_HASH];
    int *order;
    PkPhrase *phrase;
    int n_single, n_phrase, size_phrase;
    int *shape;                   /* the shapes in the dictionary */
    int n_shape;
    /* the strings by pieces, each followed by PK_TEXT_END, and what a piece is joined from */
    uint16_t *text;
    int text_at, n_text;
    PkTok *side;                  /* the positions of the functions that are being written, the innermost last */
    int n_side, size_side;
    uint16_t join[PK_MAX_TEXT][2];
} PkWriter;
#define PK_TEXT_END 0xffff

static PkTok *pk_tok(BCWriterState *s, int cls)
{
    PkWriter *w = s->pack;
    PkTok *t;
    static PkTok sink;

    if (js_resize_array(s->ctx, (void **)&w->tok, sizeof(w->tok[0]), &w->size_tok, w->n_tok + 1)) {
        w->error = true;
        return &sink;
    }
    t = &w->tok[w->n_tok++];
    memset(t, 0, sizeof(*t));
    t->cls = cls;
    return t;
}

/* Takes the tokens from `at` on away, for the end of the body. */
static void pk_put_aside(BCWriterState *s, int at)
{
    PkWriter *w = s->pack;
    int n = w->n_tok - at;

    if (w->error)
        return;
    if (js_resize_array(s->ctx, (void **)&w->side, sizeof(w->side[0]), &w->size_side, w->n_side + n)) {
        w->error = true;
        return;
    }
    memcpy(w->side + w->n_side, w->tok + at, n * sizeof(w->side[0]));
    w->n_side += n;
    w->n_tok = at;
}

static PkTok *pk_put(BCWriterState *s, int cls, int c1, int sym)
{
    PkTok *t = pk_tok(s, cls);

    t->sym = sym;
    if (pk_ctx_size[cls] > 1)
        t->k1 = PK_KEY1(cls, c1);
    return t;
}

static void pk_set_num(PkTok *t, int64_t v)
{
    uint64_t a = v >= 0 ? v : -v - 1;
    int n;

    if (v >= PK_N_MIN && v <= PK_N_MAX) {
        t->sym = v - PK_N_MIN;
        t->raw = t->nraw = 0;
        return;
    }
    n = 64 - clz64(a);
    t->sym = PK_N_BIG + 2 * n + (v < 0);
    t->nraw = n - 1;
    t->raw = (uint32_t)(a & (((uint64_t)1 << (n - 1)) - 1));
}

static PkTok *pk_num(BCWriterState *s, int cls, int c1, int64_t v)
{
    PkTok *t = pk_put(s, cls, c1, 0);
    pk_set_num(t, v);
    return t;
}

/* the last atoms named, the same one more than once if it was */
typedef struct PkRecent {
    uint32_t v[PK_RECENT];
    unsigned n;
} PkRecent;

static inline void pk_recent_add(PkRecent *r, uint32_t v)
{
    r->v[r->n++ % PK_RECENT] = v;
}

static int pk_atom(BCWriterState *s, PkRecent *r, int c1, JSAtom atom)
{
    int before = s->idx_to_atom_count, i = -1;
    uint32_t v;

    if (__JS_AtomIsTaggedInt(atom)) {
        pk_put(s, PK_ATOM, c1, PK_A_INT);
        pk_num(s, PK_ATOMINT, 0, __JS_AtomToUInt32(atom));
        return 0;
    }
    if (bc_atom_to_idx(s, &v, atom))
        return -1;
    if (r) {
        int n = min_int(r->n, PK_RECENT);
        for (i = 0; i < n && r->v[(r->n - 1 - i) % PK_RECENT] != v; i++)
            continue;
        if (i == n)
            i = -1;
        pk_recent_add(r, v);
    }
    if (s->idx_to_atom_count != before) {
        pk_put(s, PK_ATOM, c1, PK_A_NEW);
    } else if (i >= 0) {
        pk_put(s, PK_ATOM, c1, PK_A_RECENT + i);
    } else {
        PkTok *t = pk_put(s, PK_ATOM, c1, PK_A_RAW);
        t->raw = v; /* its width is known when all atoms are */
    }
    return 0;
}

/* The number of the template, or -1. */
static int pk_tpl_find(BCWriterState *s, const PkTpl *t)
{
    PkWriter *w = s->pack;
    uint32_t h = t->op;
    int i;

    for (i = 0; i < t->n; i++)
        h = h * 0x01000193 + t->v[i];
    h = (h ^ h >> 15) % PK_TPL_HASH;
    for (i = w->tpl_hash[h] - 1; i >= 0; i = w->tpl[i].next) {
        if (w->tpl[i].op == t->op && w->tpl[i].n == t->n && !memcmp(w->tpl[i].v, t->v, t->n * sizeof(t->v[0])))
            break;
    }
    if (i < 0) {
        if (js_resize_array(s->ctx, (void **)&w->tpl, sizeof(w->tpl[0]), &w->size_tpl, w->n_tpl + 1)) {
            w->error = true;
            return -1;
        }
        i = w->n_tpl++;
        w->tpl[i] = *t;
        w->tpl[i].count = 0;
        w->tpl[i].id = -1;
        w->tpl[i].next = w->tpl_hash[h] - 1;
        w->tpl_hash[h] = i + 1;
    }
    w->tpl[i].count++;
    return i;
}

static int pk_write_code(BCWriterState *s, const JSFunctionBytecode *b, PkRecent *recent, int *psites)
{
    JSContext *ctx = s->ctx;
    PkWriter *w = s->pack;
    const uint8_t *code = b->regvm_code, *p = s->allow_debug ? js_lines(b) : NULL, *p_end = p ? p + b->pc2line_len : p;
    int len = b->regvm_len, pos, n = 0, i, k, rc = -1;
    int p1 = 0, base = 0, site = 0, next_const = 0;
    int *index;
    int64_t entry = -1, last = 0;
    int32_t dline = 0, dcol = 0;

    index = js_malloc(ctx, (len + 1) * sizeof(*index));
    if (!index)
        return -1;
    for (i = 0; i <= len; i++)
        index[i] = -1;
    for (pos = 0; pos < len; pos += w->op[code[pos]].len) {
        if (w->op[code[pos]].n == 0xff)
            goto fail;
        index[pos] = n++;
    }
    if (pos != len)
        goto fail;
    for (pos = 0, i = 0; pos < len; i++) {
        int op = code[pos], q, kind = -1, next, at_ins = w->n_tok;
        const PkOp *o = &w->op[op];
        PkTok *t;
        PkTpl tpl;
        bool fits = !o->odd;
        int new_base = base;

        tpl.op = op;
        tpl.n = 0;
        t = pk_tok(s, PK_T_INS);
        t->sym = p1;
        t->k1 = pos == 0;
        pk_put(s, PK_OP, 0, op)->part = 1;
        next = pos + o->len;
        for (k = 0, q = pos + 1; k < o->n; q += o->size[k++]) {
            int reg, c;

            if (o->kind[k] != 'r')
                continue;
            reg = (o->size[k] == 1 ? code[q] : get_u16(code + q)) / sizeof(JSValue);
            if (reg - base >= -PK_R_NEAR && reg - base <= PK_R_NEAR)
                c = reg - base + PK_R_NEAR;
            else if (reg < PK_R_LOW)
                c = PK_R_NUMBER + reg;
            else
                c = PK_R_OTHER;
            pk_put(s, PK_REG, o->slot + k, c)->part = 1;
            tpl.v[tpl.n++] = c;
            if (c == PK_R_OTHER)
                pk_num(s, PK_REGN, 0, reg);
            if (k == 0)
                new_base = reg;
        }
        for (k = 0, q = pos + 1; k < o->n; k++) {
            int f = o->kind[k], need = o->size[k], slot = o->slot + k;
            uint32_t v = need == 1 ? code[q] : need == 2 ? get_u16(code + q) : get_u32(code + q);

            q += need;
            switch (f) {
            case 'r':
                break;
            case 'a':
            atom:
                if (pk_atom(s, recent, op, (JSAtom)v))
                    goto fail;
                break;
            case 'c':
                if ((op == ROP_load_const || op == ROP_binary_cpool) && kind == REG_CONST_ATOM)
                    goto atom;
                pk_num(s, PK_CONST, slot, (int64_t)v - next_const);
                if ((int64_t)v >= next_const)
                    next_const = v + 1;
                break;
            case 'u':
                pk_num(s, PK_SLOT, slot, v)->part = 1;
                fits &= v < PK_MAX_SLOT;
                tpl.v[tpl.n++] = v;
                break;
            case 's':
                pk_num(s, PK_SITE, slot, (int64_t)v - site)->part = 1;
                fits &= v == site && v != REG_IC_NONE;
                if (v != REG_IC_NONE && (int)v >= site)
                    site = v + 1;
                break;
            case 'b':
                kind = v;
                pk_num(s, PK_KIND, slot, v)->part = 1;
                tpl.v[tpl.n++] = v;
                break;
            case 'i':
                pk_num(s, PK_IMM8, slot, (int8_t)v)->part = 1;
                tpl.v[tpl.n++] = v;
                break;
            case 'I':
                pk_num(s, PK_IMM32, slot, (int32_t)v);
                break;
            case 't': {
                int64_t to = (int64_t)q + (need == 1 ? (int8_t)v : (int32_t)v);

                if (to < 0 || to >= len || index[to] < 0)
                    goto fail;
                pk_num(s, PK_BRANCH, op, index[to] - i - 1);
                break;
            }
            default:
                goto fail;
            }
        }
        if (s->allow_debug) {
            int at_pos = w->n_tok, has = 0, m;

            if (o->n_pos)
                pk_put(s, PK_POS, op, 0)->part = 1;
            for (m = 0; m < max_int(o->n_pos, 1); m++) {
                int at = pos + pk_pos_offset(m);

                /* the next entry of the position table */
                if (entry < 0 && p < p_end) {
                    unsigned c = *p++;
                    uint32_t dpc;
                    int r;

                    if (c == 0) {
                        if ((r = get_leb128(&dpc, p, p_end)) < 0)
                            goto fail;
                        p += r;
                        if ((r = get_sleb128(&dline, p, p_end)) < 0)
                            goto fail;
                        p += r;
                    } else {
                        c -= PC2LINE_OP_FIRST;
                        dpc = c / PC2LINE_RANGE;
                        dline = (int)(c % PC2LINE_RANGE) + PC2LINE_BASE;
                    }
                    if ((r = get_sleb128(&dcol, p, p_end)) < 0)
                        goto fail;
                    p += r;
                    entry = last + dpc;
                    last = entry;
                }
                if (entry != at)
                    continue;
                if (o->unobserved)
                    goto fail;
                has |= (dline == 0 ? 1 : 2) << (2 * m);
                k = w->n_tok;
                if (dline != 0)
                    pk_num(s, PK_LINE, 0, dline);
                pk_num(s, PK_COL, op, dcol);
                pk_put_aside(s, k);
                entry = -1;
            }
            if (w->error)
                goto fail;
            if (o->n_pos) {
                w->tok[at_pos].sym = has;
                tpl.v[tpl.n++] = has;
            }
        }
        k = fits ? pk_tpl_find(s, &tpl) : -1;
        if (w->error)
            goto fail;
        w->tok[at_ins].raw = k;
        p1 = op;
        base = new_base;
        pos = next;
    }
    if (entry >= 0 || p < p_end)
        goto fail;
    *psites = b->regvm_pic_count - site;
    rc = 0;
 fail:
    if (rc && !JS_HasException(ctx))
        JS_ThrowInternalError(ctx, "register program cannot be packed");
    js_free(ctx, index);
    return rc;
}

static int pk_write_function(BCWriterState *s, JSFunctionBytecode *b, const JSFunctionBytecode *parent);

/* `parent` is what is written in the place of the function around this one. */
static int pk_write_function1(BCWriterState *s, const JSFunctionBytecode *b, const JSFunctionBytecode *parent)
{
    PkWriter *w = s->pack;
    PkRecent recent;
    int i, k, flags = 0, idx = 0, next_ref = 0, sub, at_head, at_shape, objects = 0, sites = 0;
    int64_t val[PK_SHAPE_N];
    PkTpl shape;
    bool scopes;
    PkTok *t;
    const int side = w->n_side;

    if (!b->regvm_compiled) {
        JS_ThrowInternalError(s->ctx, "function without a register program");
        return -1;
    }
    /* the register count an instruction needs is recorded in 15 bits (PkNeed) */
    if (b->regvm_reg_count > 0x7fff) {
        JS_ThrowInternalError(s->ctx, "a function has too many registers to be packed");
        return -1;
    }
    recent.n = 0;
    /* the scope links and the names of all variables serve direct eval only */
    scopes = false;
    for (i = 0; i < b->regvm_len; i += w->op[b->regvm_code[i]].len) {
        if (w->op[b->regvm_code[i]].n == 0xff) {
            JS_ThrowInternalError(s->ctx, "register program cannot be packed");
            return -1;
        }
        scopes |= b->regvm_code[i] == ROP_eval || b->regvm_code[i] == ROP_apply_eval;
    }

    bc_set_flags((uint32_t *)&flags, &idx, b->has_prototype, 1);
    bc_set_flags((uint32_t *)&flags, &idx, b->has_simple_parameter_list, 1);
    bc_set_flags((uint32_t *)&flags, &idx, b->is_derived_class_constructor, 1);
    bc_set_flags((uint32_t *)&flags, &idx, b->need_home_object, 1);
    bc_set_flags((uint32_t *)&flags, &idx, b->func_kind, 2);
    bc_set_flags((uint32_t *)&flags, &idx, b->new_target_allowed, 1);
    bc_set_flags((uint32_t *)&flags, &idx, b->super_call_allowed, 1);
    bc_set_flags((uint32_t *)&flags, &idx, b->super_allowed, 1);
    bc_set_flags((uint32_t *)&flags, &idx, b->arguments_allowed, 1);
    bc_set_flags((uint32_t *)&flags, &idx, b->backtrace_barrier, 1);
    bc_set_flags((uint32_t *)&flags, &idx, s->allow_debug, 1);
    assert(idx == PK_FLAG_BITS);
    flags |= ((b->is_strict_mode ? PK_F_STRICT : 0) | (scopes ? PK_F_SCOPES : 0)) << PK_FLAG_BITS;
    val[PK_H_FLAGS] = flags;
    val[PK_H_ARGS] = b->arg_count;
    val[PK_H_VARS] = b->var_count;
    val[PK_H_DEFARGS] = b->arg_count - b->defined_arg_count;
    val[PK_H_VREFS] = b->var_ref_count;
    val[PK_H_CPOOL] = b->cpool_count;
    /* as in the plain form: the variable area is recorded for up to 126 variables */
    val[PK_H_VARAREA] = b->var_count <= 126 ? b->var_count - b->regvm_var_count + 1 : 0;
    val[PK_H_CTL] = b->regvm_ctl_count;
    val[PK_H_FILE] = s->allow_debug && w->file != b->filename;
    val[PK_H_SITES] = val[PK_H_OBJATOMS] = 0;
    val[PK_H_TEMPLATES] = b->objlit_count;
    at_shape = w->n_tok;
    pk_tok(s, PK_T_HEAD);
    for (i = 0; i < PK_SHAPE_N; i++)
        pk_num(s, PK_HEAD, i, val[i])->part = 1;
    pk_num(s, PK_HEAD, PK_H_CLOSURES, b->closure_var_count);
    pk_num(s, PK_HEAD, PK_H_REGS, b->regvm_reg_count);
    pk_num(s, PK_HEAD, PK_H_LEN, b->regvm_len);
    if (pk_atom(s, NULL, PK_A_FUNC, b->func_name))
        return -1;
    if (s->allow_debug) {
        if (val[PK_H_FILE] && pk_atom(s, NULL, PK_A_FILE, b->filename))
            return -1;
        w->file = b->filename;
        pk_num(s, PK_HEAD, PK_H_LINE, (int64_t)b->line_num - w->line);
        pk_num(s, PK_HEAD, PK_H_COL, (int64_t)b->col_num - w->col);
        w->line = b->line_num;
        w->col = b->col_num;
    }
    for (i = 0; i < b->closure_var_count; i++) {
        const JSClosureVar *cv = &b->closure_var[i];
        JSAtom name = pk_origin_name(parent, cv->closure_type, cv->var_idx);
        bool own = name != cv->var_name;

        if (!own && name != JS_ATOM_NULL && (cv->closure_type == JS_CLOSURE_LOCAL || cv->closure_type == JS_CLOSURE_ARG))
            own = !pk_keeps_name(&parent->vardefs[cv->closure_type == JS_CLOSURE_ARG ? cv->var_idx : parent->arg_count + cv->var_idx]);

        pk_put(s, PK_CFLAG, 0, cv->closure_type | cv->is_const << 3 | cv->is_lexical << 4 | cv->var_kind << 5 | own << 9);
        pk_num(s, PK_CIDX, cv->closure_type, cv->var_idx);
        if (own && pk_atom(s, NULL, PK_A_CLOSURE, cv->var_name))
            return -1;
    }
    at_head = w->n_tok;
    pk_num(s, PK_HEAD, PK_H_SUBATOMS, 0);
    sub = s->idx_to_atom_count;

    pk_tok(s, PK_T_BODY);
    /* the objects among the constants are written first, so that the atoms they name have the first numbers */
    for (i = 0; i < b->cpool_count; i++)
        objects += JS_VALUE_GET_TAG(b->cpool[i]) != JS_TAG_FUNCTION_BYTECODE;
    idx = s->dbuf.size;
    for (i = 0; i < b->cpool_count && objects; i++) {
        if (JS_VALUE_GET_TAG(b->cpool[i]) != JS_TAG_FUNCTION_BYTECODE && JS_WriteObjectRec(s, b->cpool[i]))
            return -1;
    }
    objects = s->dbuf.size - idx;
    val[PK_H_OBJATOMS] = s->idx_to_atom_count - sub;
    for (i = 0; i < b->arg_count + b->var_count; i++) {
        const JSVarDef *vd = &b->vardefs[i];
        bool named = scopes || pk_keeps_name(vd);

        pk_put(s, PK_VFLAG, i >= b->arg_count, vd->var_kind | vd->is_const << 4 | vd->is_lexical << 5 | vd->is_captured << 6 | named << 7);
        if (named && pk_atom(s, &recent, PK_A_VAR, vd->var_name))
            return -1;
        if (vd->is_captured) {
            pk_num(s, PK_VREF, 0, vd->var_ref_idx - next_ref);
            next_ref = vd->var_ref_idx + 1;
        }
        if (scopes) {
            pk_num(s, PK_HEAD, PK_H_SCOPE, vd->scope_level);
            pk_num(s, PK_HEAD, PK_H_SCOPENEXT, vd->scope_next);
        }
    }
    for (i = 0; i < b->cpool_count; i++)
        pk_put(s, PK_CKIND, 0, JS_VALUE_GET_TAG(b->cpool[i]) != JS_TAG_FUNCTION_BYTECODE);
    if (pk_write_code(s, b, &recent, &sites))
        return -1;
    val[PK_H_SITES] = sites;
    if (w->error)
        return -1;
    shape.op = PK_TPL_SHAPE;
    shape.n = PK_SHAPE_N;
    for (i = 0, k = 1; i < PK_SHAPE_N; i++) {
        pk_set_num(&w->tok[at_shape + 1 + i], val[i]);
        shape.v[i] = val[i];
        k &= shape.v[i] == val[i];
    }
    k = k ? pk_tpl_find(s, &shape) : -1;
    w->tok[at_shape].raw = k;
    for (i = 0; i < b->objlit_count; i++) {
        JSObjLitTemplate *tpl = &b->objlit_tab[i];

        pk_num(s, PK_HEAD, PK_H_PROPS, tpl->prop_count);
        for (k = 0; k < tpl->prop_count; k++) {
            if (pk_atom(s, &recent, PK_A_TEMPLATE, js_objlit_template_atom(tpl, k)))
                return -1;
        }
    }
    pk_tok(s, PK_T_ALIGN);
    if (objects) {
        t = pk_tok(s, PK_T_BYTES);
        t->k1 = idx;
        t->raw = objects;
    }
    for (i = 0; i < b->cpool_count; i++) {
        if (JS_VALUE_GET_TAG(b->cpool[i]) == JS_TAG_FUNCTION_BYTECODE && pk_write_function(s, JS_VALUE_GET_PTR(b->cpool[i]), b))
            return -1;
    }
    if (w->n_side > side) {
        pk_tok(s, PK_T_BACK);
        for (i = side; i < w->n_side; i++)
            *pk_tok(s, 0) = w->side[i];
        pk_tok(s, PK_T_END);
        w->n_side = side;
    }
    pk_tok(s, PK_T_END);
    if (w->error)
        return -1;
    pk_set_num(&w->tok[at_head], s->idx_to_atom_count - sub);
    /* the next function is a sibling */
    w->line = b->line_num;
    w->col = b->col_num;
    w->file = b->filename;
    return 0;
}

static int pk_write_function(BCWriterState *s, JSFunctionBytecode *b, const JSFunctionBytecode *parent)
{
    JSContext *ctx = b->realm;
    JSWrittenFunction *copy;
    const JSFunctionBytecode *w = js_begin_write_function(ctx, b, &copy);
    int ret = w ? pk_write_function1(s, w, parent) : -1;

    js_end_write_function(ctx, copy);
    return ret;
}

/* The outermost function: its place in the object's bytes is remembered, the symbols are written once all are known. */
static int pk_write_root(BCWriterState *s, JSFunctionBytecode *b)
{
    PkTok *t;

    bc_put_u8(s, BC_TAG_REGVM_PACKED);
    bc_put_leb128(s, s->idx_to_atom_count);
    s->pack->line = s->pack->col = 0;
    s->pack->file = JS_ATOM_NULL;
    t = pk_tok(s, PK_T_BYTES); /* everything up to here */
    t->k1 = s->pack_done;
    t->raw = s->dbuf.size - s->pack_done;
    if (pk_write_function(s, b, NULL))
        return -1;
    pk_tok(s, PK_T_ALIGN);
    s->pack_done = s->dbuf.size;
    return 0;
}

/* Choose the pieces of text, each joined from two before it or bytes, and write all strings by them to w->text. */
static int pk_make_text(BCWriterState *s)
{
    JSContext *ctx = s->ctx;
    JSRuntime *rt = ctx->rt;
    PkWriter *w = s->pack;
    int i, k, n = 0, m, max = 256 + PK_MAX_TEXT;
    uint32_t *cnt = NULL;
    uint8_t len[256 + PK_MAX_TEXT];

    for (i = 0; i < s->idx_to_atom_count; i++) {
        JSAtom atom = s->idx_to_atom[i];
        if (!__JS_AtomIsConst(atom) && !rt->atom_array[atom]->is_wide_char)
            n += rt->atom_array[atom]->len;
    }
    w->text = js_malloc(ctx, (n + s->idx_to_atom_count + 1) * sizeof(*w->text));
    cnt = js_malloc(ctx, (size_t)max * max * sizeof(*cnt));
    if (!w->text || !cnt) {
        js_free(ctx, cnt);
        return -1;
    }
    for (i = n = 0; i < s->idx_to_atom_count; i++) {
        JSAtom atom = s->idx_to_atom[i];
        if (!__JS_AtomIsConst(atom) && !rt->atom_array[atom]->is_wide_char) {
            JSAtomStruct *p = rt->atom_array[atom];
            for (k = 0; k < p->len; k++)
                w->text[n++] = str8(p)[k];
        }
        w->text[n++] = PK_TEXT_END;
    }
    memset(len, 1, sizeof(len));
    while (w->n_text < PK_MAX_TEXT) {
        uint8_t used[256 + PK_MAX_TEXT] = { 0 }; /* a piece is in one pair of a round */
        int first = w->n_text;

        memset(cnt, 0, (size_t)max * max * sizeof(*cnt));
        for (i = 0; i + 1 < n; i++) {
            int a = w->text[i], b = w->text[i + 1];
            if (a != PK_TEXT_END && b != PK_TEXT_END && len[a] + len[b] <= 8)
                cnt[a * max + b]++;
        }
        for (k = 0; k < 32 && w->n_text < PK_MAX_TEXT; k++) {
            uint32_t most = 5;
            int at = -1, a, b;
            for (a = 0; a < 256 + first; a++) {
                if (used[a])
                    continue;
                for (b = 0; b < 256 + first; b++) {
                    if (cnt[a * max + b] > most && !used[b]) {
                        most = cnt[a * max + b];
                        at = a * max + b;
                    }
                }
            }
            if (at < 0)
                break;
            a = at / max;
            b = at % max;
            used[a] = used[b] = 1;
            w->join[w->n_text][0] = a;
            w->join[w->n_text][1] = b;
            len[256 + w->n_text++] = len[a] + len[b];
        }
        if (w->n_text == first)
            break;
        for (i = m = 0; i < n; i++) {
            int a = w->text[i];
            if (i + 1 < n && a != PK_TEXT_END && used[a]) {
                for (k = first; k < w->n_text && (w->join[k][0] != a || w->join[k][1] != w->text[i + 1]); k++)
                    continue;
                if (k < w->n_text) {
                    a = 256 + k;
                    i++;
                }
            }
            w->text[m++] = a;
        }
        n = m;
    }
    js_free(ctx, cnt);
    return 0;
}

static int pk_write_strings(BCWriterState *s, int first)
{
    JSRuntime *rt = s->ctx->rt;
    int i, k, n = min_int(s->idx_to_atom_count, first + PK_GROUP);

    for (i = first; i < n; i++) {
        JSAtom atom = s->idx_to_atom[i];
        JSAtomStruct *p;
        PkTok *t;

        if (__JS_AtomIsConst(atom)) {
            t = pk_put(s, PK_ATYPE, 0, 0);
            t->raw = atom;
            t->nraw = 16;
            s->pack->text_at++;
            continue;
        }
        p = rt->atom_array[atom];
        assert(p->atom_type != JS_ATOM_TYPE_PRIVATE);
        pk_put(s, PK_ATYPE, 0, p->atom_type << 1 | p->is_wide_char);
        pk_num(s, PK_ALEN, 0, p->len);
        if (p->is_wide_char) {
            for (k = 0; k < p->len; k++) {
                t = pk_put(s, PK_CHAR, 0, str16(p)[k] & 0xff);
                t->raw = str16(p)[k] >> 8;
                t->nraw = 8;
            }
        } else {
            while (s->pack->text[s->pack->text_at] != PK_TEXT_END)
                pk_put(s, PK_CHAR, 0, s->pack->text[s->pack->text_at++]);
        }
        s->pack->text_at++;
    }
    pk_tok(s, PK_T_ALIGN);
    pk_tok(s, PK_T_END);
    return s->pack->error ? -1 : 0;
}

static int pk_cmp_u64(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

/* a symbol and its count, or two trees joined */
typedef struct PkNode {
    uint32_t n;
    int16_t left, right;
    uint16_t sym;
} PkNode;

static int pk_cmp_node(const void *a, const void *b)
{
    const PkNode *x = a, *y = b;
    return x->n != y->n ? (x->n > y->n) - (x->n < y->n) : (x->sym > y->sym) - (x->sym < y->sym);
}

/* Code lengths of at most `limit` for the counts `cnt`. A single symbol takes no bits. */
static void pk_lengths(const uint32_t *cnt, int n, int limit, uint8_t *len, PkNode *q, uint8_t *depth)
{
    int i, lo, hi, end, total, over;

    if (n == 1) {
        len[0] = 0;
        return;
    }
    for (i = 0; i < n; i++) {
        q[i].n = cnt[i];
        q[i].sym = i;
        q[i].left = q[i].right = -1;
    }
    qsort(q, n, sizeof(*q), pk_cmp_node);
    /* leaves in order, joined trees behind them, also in order */
    lo = 0;
    hi = end = n;
    while (n - lo + end - hi > 1) {
        int pick[2];
        for (i = 0; i < 2; i++)
            pick[i] = lo < n && (hi == end || q[lo].n <= q[hi].n) ? lo++ : hi++;
        q[end].n = q[pick[0]].n + q[pick[1]].n;
        q[end].left = pick[0];
        q[end].right = pick[1];
        end++;
    }
    depth[end - 1] = 0;
    for (i = end - 1; i >= n; i--)
        depth[q[i].left] = depth[q[i].right] = min_int(depth[i] + 1, 255);
    /* cut to the limit, then lengthen the rarest codes until the lengths fit again */
    total = 0;
    for (i = 0; i < n; i++) {
        if (depth[i] > limit)
            depth[i] = limit;
        total += 1 << (limit - depth[i]);
    }
    over = total - (1 << limit);
    while (over > 0) {
        for (i = 0; i < n && depth[i] == limit; i++)
            continue;
        /* the longest code that can still grow */
        for (lo = i; i < n; i++) {
            if (depth[i] < limit && depth[i] > depth[lo])
                lo = i;
        }
        over -= 1 << (limit - depth[lo] - 1);
        depth[lo]++;
    }
    /* give what is left to the most frequent */
    for (i = n - 1; i >= 0 && over < 0; i--) {
        while (depth[i] > 1 && (1 << (limit - depth[i])) <= -over) {
            over += 1 << (limit - depth[i]);
            depth[i]--;
        }
    }
    for (i = 0; i < n; i++)
        len[q[i].sym] = depth[i];
}

/* bits of a symbol's entry in a table: how far it is from the one before, in 3-bit steps, and its length */
static int pk_entry_bits(int gap)
{
    int n = 4 + 3;
    for (gap >>= 2; gap; gap >>= 2)
        n += 3;
    return n;
}
#define PK_TABLE_BITS 26 /* about what a table takes apart from its entries */

static const PkCode *pk_find_code(const PkWriter *w, uint32_t key)
{
    int a = 0, b = w->n_tab - 1;

    while (a <= b) {
        int m = (a + b) >> 1;
        if (w->tab[m].key == key)
            return &w->tab[m];
        if (w->tab[m].key < key)
            a = m + 1;
        else
            b = m - 1;
    }
    return NULL;
}

static int pk_find_sym(const PkWriter *w, const PkCode *c, int sym)
{
    int a = c->first, b = c->first + c->n - 1;

    while (a <= b) {
        int m = (a + b) >> 1;
        if (w->sym[m] == sym)
            return m;
        if (w->sym[m] < sym)
            a = m + 1;
        else
            b = m - 1;
    }
    return -1;
}

typedef struct PkScratch {
    uint32_t cnt[PK_MAX_SYM + 1];
    uint16_t sym[PK_MAX_SYM + 1];
    uint8_t len[PK_MAX_SYM + 1];
    uint8_t depth[2 * PK_MAX_SYM + 2];
    PkNode node[2 * PK_MAX_SYM + 2];
} PkScratch;

/* The table of one context from its run of sorted (key, symbol) words. Symbols seen at most `least` times go without a code. */
static int pk_build(const uint64_t *v, int n, PkScratch *x, uint32_t key, int least)
{
    int i, m = 0, codes = pk_table_codes(key);
    uint32_t rare = 0;

    for (i = 0; i < n; i++) {
        int sym = v[i] & 0xffff;
        if (m == 0 || x->sym[m - 1] != sym) {
            x->sym[m] = sym;
            x->cnt[m++] = 0;
        }
        x->cnt[m - 1]++;
    }
    for (;; least++) {
        int keep = 0;
        for (i = 0; i < m; i++)
            keep += (int)x->cnt[i] > least;
        if (keep < codes)
            break;
    }
    for (i = n = 0; i < m; i++) {
        if ((int)x->cnt[i] > least) {
            x->sym[n] = x->sym[i];
            x->cnt[n++] = x->cnt[i];
        } else {
            rare += x->cnt[i];
        }
    }
    m = n;
    if (rare || key >> 30 == 0) {
        x->sym[m] = PK_ESC;
        x->cnt[m++] = rare + 1;
    }
    pk_lengths(x->cnt, m, pk_table_bits(key), x->len, x->node, x->depth);
    return m;
}

/* What a table's memory costs the reader, in bits of the file: a cache line of codes that are seldom used is worth its size in raw bits. */
#define PK_MEMORY_BITS(max_len) (12 << (max_len))

static int pk_add_table(BCWriterState *s, uint32_t key, const PkScratch *x, int m)
{
    JSContext *ctx = s->ctx;
    PkWriter *w = s->pack;

    if (js_resize_array(ctx, (void **)&w->tab, sizeof(w->tab[0]), &w->size_tab, w->n_tab + 1))
        return -1;
    if (w->n_sym + m > w->size_sym) {
        int size = w->size_sym * 2 + m + 1024;
        uint16_t *a = js_realloc(ctx, w->sym, size * sizeof(*a)), *b;
        uint8_t *c;
        if (!a)
            return -1;
        w->sym = a;
        if (!(b = js_realloc(ctx, w->code, size * sizeof(*b))))
            return -1;
        w->code = b;
        if (!(c = js_realloc(ctx, w->len, size)))
            return -1;
        w->len = c;
        w->size_sym = size;
    }
    w->tab[w->n_tab++] = (PkCode){ .key = key, .first = w->n_sym, .n = m };
    memcpy(w->sym + w->n_sym, x->sym, m * sizeof(x->sym[0]));
    memcpy(w->len + w->n_sym, x->len, m);
    pk_make_codes(x->len, m, w->code + w->n_sym);
    w->n_sym += m;
    return 0;
}

static int pk_cmp_code(const void *a, const void *b)
{
    const PkCode *x = a, *y = b;
    return (x->key > y->key) - (x->key < y->key);
}

/* Choose the contexts with a table of their own: one is kept when its table and codes take less than its symbols do under the class's code,
   with as many of its rare symbols escaped as is best. */
static int pk_make_tables(BCWriterState *s)
{
    JSContext *ctx = s->ctx;
    PkWriter *w = s->pack;
    int i, j, k, n, n_up, rc = -1;
    uint64_t *v = js_malloc(ctx, (w->n_tok + 1) * sizeof(*v)), *u = js_malloc(ctx, (w->n_tok + 1) * sizeof(*u));
    PkScratch *x = js_malloc(ctx, sizeof(*x)), *y = js_malloc(ctx, sizeof(*y));
    uint32_t up_key = 0;
    int my = 0;
    uint8_t *up_len = js_malloc(ctx, PK_MAX_SYM);

    if (!v || !u || !x || !y || !up_len)
        goto done;
    /* v: the symbols with a context; u: what the classes' codes would be made from without any */
    n = n_up = 0;
    for (i = 0; i < w->n_tok; i++) {
        const PkTok *t = &w->tok[i];
        if (t->cls >= PK_CLASSES)
            continue;
        if (t->k1)
            v[n++] = (uint64_t)t->k1 << 32 | t->sym;
        u[n_up++] = (uint64_t)PK_KEY0(t->cls) << 32 | t->sym;
    }
    qsort(v, n, sizeof(*v), pk_cmp_u64);
    qsort(u, n_up, sizeof(*u), pk_cmp_u64);
    for (i = 0; i < n; i = j) {
        uint32_t key = v[i] >> 32, up = PK_KEY0(PK_KEY_CLASS(key));
        int least, best = -1, m, esc;
        int64_t other = 0, cost = 0;

        for (j = i; j < n && (uint32_t)(v[j] >> 32) == key; j++)
            continue;
        if (up != up_key || my == 0) {
            int a = 0, b = n_up;
            while (a < b) {
                int c = (a + b) >> 1;
                if ((uint32_t)(u[c] >> 32) < up)
                    a = c + 1;
                else
                    b = c;
            }
            for (b = a; b < n_up && (uint32_t)(u[b] >> 32) == up; b++)
                continue;
            my = pk_build(u + a, b - a, y, up, 0);
            memset(up_len, y->len[my - 1] + PK_SYM_BITS, PK_MAX_SYM); /* escaped */
            for (k = 0; k < my; k++)
                up_len[y->sym[k]] = y->len[k];
            up_key = up;
        }
        for (k = i; k < j; k++)
            other += up_len[v[k] & 0xffff];
        for (least = 0; least < 4; least++) {
            int64_t own = PK_TABLE_BITS;
            int z = 0, max = 0;

            m = pk_build(v + i, j - i, x, key, least);
            esc = x->sym[m - 1] == PK_ESC ? x->len[m - 1] : 0;
            for (k = 0; k < m; k++) {
                own += pk_entry_bits(k ? x->sym[k] - x->sym[k - 1] : x->sym[0]);
                max = max_int(max, x->len[k]);
            }
            for (k = i; k < j; k++) {
                int sym = v[k] & 0xffff;
                while (z < m && x->sym[z] < sym)
                    z++;
                own += z < m && x->sym[z] == sym && sym != PK_ESC ? x->len[z] : esc + up_len[sym];
            }
            own += PK_MEMORY_BITS(max);
            if (own < other && (best < 0 || own < cost)) {
                best = least;
                cost = own;
            }
        }
        if (best >= 0) {
            m = pk_build(v + i, j - i, x, key, best);
            if (pk_add_table(s, key, x, m))
                goto done;
        }
    }
    /* the tables of the classes: for the symbols without a context, or whose context has no table or no code for them */
    n = 0;
    for (i = 0; i < w->n_tok; i++) {
        PkTok *t = &w->tok[i];
        const PkCode *c;
        if (t->cls >= PK_CLASSES)
            continue;
        if (t->k1) {
            c = pk_find_code(w, t->k1);
            if (!c)
                t->k1 = 0;
            else if (pk_find_sym(w, c, t->sym) >= 0)
                continue;
        }
        v[n++] = (uint64_t)PK_KEY0(t->cls) << 32 | t->sym;
    }
    qsort(v, n, sizeof(*v), pk_cmp_u64);
    for (i = 0; i < n; i = j) {
        uint32_t key = v[i] >> 32;
        for (j = i; j < n && (uint32_t)(v[j] >> 32) == key; j++)
            continue;
        if (pk_add_table(s, key, x, pk_build(v + i, j - i, x, key, 0)))
            goto done;
    }
    qsort(w->tab, w->n_tab, sizeof(w->tab[0]), pk_cmp_code);
    rc = 0;
 done:
    js_free(ctx, v);
    js_free(ctx, u);
    js_free(ctx, x);
    js_free(ctx, y);
    js_free(ctx, up_len);
    return rc;
}

typedef struct PkBits {
    DynBuf *d;
    uint64_t w;
    int n;
} PkBits;

static void pk_bits(PkBits *b, uint32_t v, int n)
{
    b->w |= (uint64_t)v << b->n;
    b->n += n;
    while (b->n >= 8) {
        dbuf_putc(b->d, (uint8_t)b->w);
        b->w >>= 8;
        b->n -= 8;
    }
}

static void pk_align(PkBits *b)
{
    if (b->n > 0)
        pk_bits(b, 0, 8 - b->n);
}

static void pk_leb(PkBits *b, uint32_t v)
{
    for (; v > 0x7f; v >>= 7)
        pk_bits(b, (v & 0x7f) | 0x80, 8);
    pk_bits(b, v, 8);
}

static int pk_emit_to(BCWriterState *s, int i, int end, DynBuf *d, DynBuf *bodies);

/* Write the tokens from `i` up to a PK_T_END, or to `end`; returns the index behind, or -1. The bodies of the functions one after another come
   behind the last of their heads. */
static int pk_emit(BCWriterState *s, int i, int end, DynBuf *d)
{
    DynBuf bodies;

    js_dbuf_init(s->ctx, &bodies);
    i = pk_emit_to(s, i, end, d, &bodies);
    dbuf_put(d, bodies.buf, bodies.size);
    if (dbuf_error(&bodies))
        i = -1;
    dbuf_free(&bodies);
    return i;
}

static int pk_emit_to(BCWriterState *s, int i, int end, DynBuf *d, DynBuf *bodies)
{
    PkWriter *w = s->pack;
    PkBits b = { d, 0, 0 };

    for (; i < end; i++) {
        const PkTok *t = &w->tok[i];
        const PkCode *c;
        uint32_t key;
        int k;

        switch (t->cls) {
        case PK_T_END:
            pk_align(&b);
            return i + 1;
        case PK_T_ALIGN:
            pk_align(&b);
            continue;
        case PK_T_BYTES:
            dbuf_put(d, bodies->buf, bodies->size);
            bodies->size = 0;
            dbuf_put(d, s->dbuf.buf + t->k1, t->raw);
            continue;
        case PK_T_BODY: {
            DynBuf body;

            js_dbuf_init(s->ctx, &body);
            i = pk_emit(s, i + 1, end, &body);
            if (i < 0 || dbuf_error(&body)) {
                dbuf_free(&body);
                return -1;
            }
            i--;
            pk_leb(&b, body.size);
            pk_align(&b);
            dbuf_put(bodies, body.buf, body.size);
            dbuf_free(&body);
            continue;
        }
        case PK_T_BACK: {
            DynBuf back;
            size_t at;

            js_dbuf_init(s->ctx, &back);
            i = pk_emit(s, i + 1, end, &back);
            if (i < 0 || dbuf_error(&back)) {
                dbuf_free(&back);
                return -1;
            }
            i--;
            pk_align(&b);
            dbuf_put(d, bodies->buf, bodies->size);
            bodies->size = 0;
            for (at = back.size; at > 0; at--)
                dbuf_putc(d, back.buf[at - 1]);
            dbuf_free(&back);
            continue;
        }
        default:
            break;
        }
        for (key = t->k1 ? t->k1 : PK_KEY0(t->cls);; key = PK_KEY0(t->cls)) {
            c = pk_find_code(w, key);
            if (!c)
                return -1;
            k = pk_find_sym(w, c, t->sym);
            if (k >= 0) {
                pk_bits(&b, w->code[k], w->len[k]);
                break;
            }
            k = pk_find_sym(w, c, PK_ESC);
            if (k < 0)
                return -1;
            pk_bits(&b, w->code[k], w->len[k]);
            if (key >> 30 == 0) {
                pk_bits(&b, t->sym, PK_SYM_BITS);
                break;
            }
        }
        pk_bits(&b, t->raw & 0xffff, min_int(t->nraw, 16));
        if (t->nraw > 16)
            pk_bits(&b, t->raw >> 16, t->nraw - 16);
    }
    pk_align(&b);
    return i;
}

/* the atoms that are named by number most often get symbols of their own */
static int pk_make_hot(BCWriterState *s)
{
    PkWriter *w = s->pack;
    int n = s->first_atom + s->idx_to_atom_count, i, least;
    uint32_t *cnt = js_mallocz(s->ctx, (n + 1) * sizeof(*cnt));

    w->hot = js_malloc(s->ctx, PK_MAX_HOT * sizeof(*w->hot));
    if (!cnt || !w->hot) {
        js_free(s->ctx, cnt);
        return -1;
    }
    for (i = 0; i < w->n_tok; i++) {
        PkTok *t = &w->tok[i];
        if (t->cls == PK_ATOM && t->sym == PK_A_RAW)
            cnt[t->raw]++;
    }
    for (least = 3;; least++) {
        int k = 0;
        for (i = 0; i < n; i++)
            k += cnt[i] >= least;
        if (k <= PK_MAX_HOT)
            break;
    }
    for (i = 0; i < n; i++) {
        if (cnt[i] >= least) {
            w->hot[w->n_hot++] = i;
            cnt[i] = w->n_hot;    /* its place plus one */
        } else {
            cnt[i] = 0;
        }
    }
    for (i = 0; i < w->n_tok; i++) {
        PkTok *t = &w->tok[i];
        if (t->cls == PK_ATOM && t->sym == PK_A_RAW && cnt[t->raw]) {
            t->sym = PK_A_HOT + cnt[t->raw] - 1;
            t->raw = t->nraw = 0;
        } else if (t->cls == PK_ATOM && t->sym == PK_A_RAW) {
            t->nraw = pk_atom_bits(s->idx_to_atom_count);
        }
    }
    js_free(s->ctx, cnt);
    return 0;
}

/* Order of the dictionary's templates: the often used ones together, as the reader has them in its cache then; by opcode, then operands. */
static int pk_tpl_heat(const PkTpl *t)
{
    return t->op == PK_TPL_SHAPE ? 0 : t->count >= 256 ? 0 : t->count >= 32 ? 1 : 2;
}

static int pk_cmp_tpl(const void *a, const void *b, void *opaque)
{
    const PkTpl *tpl = opaque, *x = &tpl[*(const int *)a], *y = &tpl[*(const int *)b];
    int i;

    i = pk_tpl_heat(x) - pk_tpl_heat(y);
    if (i)
        return i;
    if (x->op != y->op)
        return x->op - y->op;
    for (i = 0; i < x->n; i++) {
        if (x->v[i] != y->v[i])
            return x->v[i] - y->v[i];
    }
    return 0;
}

typedef struct PkJoin {
    double gain;
    uint64_t pair;
    int id;
} PkJoin;

static int pk_cmp_gain(const void *a, const void *b)
{
    const PkJoin *x = a, *y = b;
    return x->gain != y->gain ? (x->gain < y->gain) - (x->gain > y->gain) : (x->pair > y->pair) - (x->pair < y->pair);
}

static int pk_cmp_pair(const void *a, const void *b)
{
    const PkJoin *x = a, *y = b;
    return (x->pair > y->pair) - (x->pair < y->pair);
}

static int pk_new_phrase(BCWriterState *s, int a, int b, const PkTpl *t)
{
    PkWriter *w = s->pack;
    PkPhrase *p;

    if (js_resize_array(s->ctx, (void **)&w->phrase, sizeof(w->phrase[0]), &w->size_phrase, w->n_phrase + 1))
        return -1;
    p = &w->phrase[w->n_phrase];
    p->a = a;
    p->b = b;
    p->len = a < 0 ? 1 : w->phrase[a].len + w->phrase[b].len;
    p->size = t ? w->op[t->op].len : w->phrase[a].size + w->phrase[b].size;
    p->ends_open = t ? w->op[t->op].dst && t->v[0] >= PK_R_OTHER : w->phrase[b].ends_open;
    p->count = 0;
    p->id = w->n_phrase;
    return w->n_phrase++;
}

/* the templates of a phrase */
static int pk_phrase_parts(const PkWriter *w, int id, int *out)
{
    int n;

    if (w->phrase[id].a < 0) {
        *out = id;
        return 1;
    }
    n = pk_phrase_parts(w, w->phrase[id].a, out);
    return n + pk_phrase_parts(w, w->phrase[id].b, out + n);
}

#define PK_JOIN_ROUNDS 40
#define PK_JOIN_BATCH  250
#define PK_DICT_SIZE   250000      /* bytes of instructions in the dictionary: an open operand or a piece has at least four, or is a template's position */
#define PK_JOIN_GAIN   40         /* bits: about what a phrase takes in the dictionary and in the tables */

/* The least uses of a template and of a phrase in the dictionary. Fewer would make the file a little smaller, but a program that starts runs a
   small part of its code, and making an entry for a single use takes longer than reading the instruction without one. */
#define PK_LEAST_USES  8

/* bits of what a template that is used `count` times takes in the dictionary, for each use, with what it costs the reader */
#define PK_TPL_SHARE(count) (160.0 / (count))

/* A template that is seldom used may be one that is often used but for a register or two: leave those open. */
static int pk_open_registers(BCWriterState *s)
{
    JSContext *ctx = s->ctx;
    PkWriter *w = s->pack;
    int i, k, m, n = 0, round, mask, n_regs, rc = -1, n_tpl = w->n_tpl;
    uint32_t *own = js_malloc(ctx, (w->n_tpl + 1) * sizeof(*own)), *to = js_malloc(ctx, (w->n_tpl + 1) * sizeof(*to));

    if (!own || !to)
        goto done;
    for (i = 0; i < n_tpl; i++) {
        own[i] = w->tpl[i].count;
        to[i] = i;
        n += w->tpl[i].op != PK_TPL_SHAPE ? own[i] : 0;
    }
    /* first by how often each variant could be used, then by how often it is */
    for (round = 0; round < 3; round++) {
        for (i = 0; i < n_tpl; i++) {
            PkTpl t = w->tpl[i];
            const PkOp *o = &w->op[t.op];
            double best;

            if (t.op == PK_TPL_SHAPE || own[i] >= 12)
                continue;
            for (k = n_regs = 0; k < o->n; k++)
                n_regs += o->kind[k] == 'r';
            best = own[i] < PK_LEAST_USES ? 1e9 : log2((double)n / own[i]) + PK_TPL_SHARE(own[i]);
            if (round > 0)
                to[i] = i;
            for (mask = 1; mask < 1 << n_regs; mask++) {
                PkTpl v = t;
                double cost;

                for (k = m = 0; k < n_regs; k++) {
                    if (mask >> k & 1) {
                        if (v.v[k] >= PK_R_OTHER)
                            break;
                        v.v[k] = PK_R_OPEN;
                        m++;
                    }
                }
                if (k < n_regs || m > 2)
                    continue;
                k = pk_tpl_find(s, &v);
                if (k < 0)
                    goto done;
                w->tpl[k].count--;
                if (round == 0) {
                    w->tpl[k].count += own[i];
                    continue;
                }
                if (w->tpl[k].count < PK_LEAST_USES)
                    continue;
                cost = log2((double)n / w->tpl[k].count) + PK_TPL_SHARE(w->tpl[k].count) + 5.5 * m;
                if (cost < best) {
                    best = cost;
                    to[i] = k;
                }
            }
        }
        if (round == 0)
            continue;
        for (i = 0; i < w->n_tpl; i++) {
            if (w->tpl[i].op != PK_TPL_SHAPE)
                w->tpl[i].count = 0;
        }
        for (i = 0; i < n_tpl; i++) {
            if (w->tpl[i].op != PK_TPL_SHAPE)
                w->tpl[to[i]].count += own[i];
        }
    }
    for (i = 0; i < w->n_tok; i++) {
        PkTok *t = &w->tok[i];
        if (t->cls == PK_T_INS && (int)t->raw >= 0)
            t->raw = to[t->raw];
    }
    rc = 0;
 done:
    js_free(ctx, own);
    js_free(ctx, to);
    return rc;
}

/* Choose the dictionary: the templates used often enough, then phrases, joined from the pairs that follow each other more often than their
   parts would by chance. Then replace the instructions by phrases, and drop the parts of every template that has one. */
static int pk_make_phrases(BCWriterState *s)
{
    JSContext *ctx = s->ctx;
    PkWriter *w = s->pack;
    int i, j, k, n = 0, m, round, least, room, rc = -1;
    int *seq = NULL, *use = NULL;
    uint64_t *pair = NULL;
    PkJoin *join = NULL;

    if (pk_open_registers(s))
        return -1;
    for (i = 0; i < w->n_tok; i++)
        n += w->tok[i].cls == PK_T_INS;
    for (least = PK_LEAST_USES;; least++) {
        w->n_single = 0;
        for (i = 0; i < w->n_tpl; i++)
            w->n_single += w->tpl[i].op != PK_TPL_SHAPE && w->tpl[i].count >= (uint32_t)least;
        if (w->n_single <= PK_MAX_PHRASE * 2 / 3)
            break;
    }
    w->order = js_malloc(ctx, (w->n_single + 1) * sizeof(*w->order));
    seq = js_malloc(ctx, (2 * n + 1) * sizeof(*seq)); /* a function's end takes an entry */
    pair = js_malloc(ctx, (2 * n + 1) * sizeof(*pair));
    if (!w->order || !seq || !pair)
        goto done;
    for (i = k = 0; i < w->n_tpl; i++) {
        if (w->tpl[i].op != PK_TPL_SHAPE && w->tpl[i].count >= (uint32_t)least)
            w->order[k++] = i;
    }
    w->shape = js_malloc(ctx, (w->n_tpl + 1) * sizeof(*w->shape));
    if (!w->shape)
        goto done;
    for (i = 0; i < w->n_tpl; i++) {
        if (w->tpl[i].op == PK_TPL_SHAPE && w->tpl[i].count > 1 && w->n_shape < PK_SHAPE_ESC)
            w->shape[w->n_shape++] = i;
    }
    rqsort(w->shape, w->n_shape, sizeof(*w->shape), pk_cmp_tpl, w->tpl);
    for (i = 0; i < w->n_shape; i++)
        w->tpl[w->shape[i]].id = i;
    rqsort(w->order, w->n_single, sizeof(*w->order), pk_cmp_tpl, w->tpl);
    for (i = 0; i < w->n_single; i++) {
        w->tpl[w->order[i]].id = i;
        if (pk_new_phrase(s, -1, -1, &w->tpl[w->order[i]]) < 0)
            goto done;
    }
    for (i = n = 0; i < w->n_tok; i++) {
        const PkTok *t = &w->tok[i];
        if (t->cls != PK_T_INS)
            continue;
        if (t->k1)
            seq[n++] = -2;
        seq[n++] = (int)t->raw < 0 ? -1 : w->tpl[t->raw].id;
    }
    for (round = 0; round < PK_JOIN_ROUNDS && w->n_phrase < PK_MAX_PHRASE; round++) {
        int n_join = 0, size_join = 0, total = 0;

        js_free(ctx, use);
        js_free(ctx, join);
        join = NULL;
        use = js_mallocz(ctx, (w->n_phrase + 1) * sizeof(*use));
        if (!use)
            goto done;
        for (i = m = 0; i < n; i++) {
            if (seq[i] < 0)
                continue;
            use[seq[i]]++;
            total++;
            if (i + 1 < n && seq[i + 1] >= 0 && !w->phrase[seq[i]].ends_open && w->phrase[seq[i]].len + w->phrase[seq[i + 1]].len <= PK_PHRASE_LEN &&
                w->phrase[seq[i]].size + w->phrase[seq[i + 1]].size <= PK_PHRASE_SIZE)
                pair[m++] = (uint64_t)seq[i] << 32 | seq[i + 1];
        }
        qsort(pair, m, sizeof(*pair), pk_cmp_u64);
        for (i = 0; i < m; i = j) {
            double gain;
            for (j = i; j < m && pair[j] == pair[i]; j++)
                continue;
            if (j - i < 6)
                continue;
            gain = (j - i) * log2((double)(j - i) * total / ((double)use[pair[i] >> 32] * use[(uint32_t)pair[i]]));
            if (gain <= PK_JOIN_GAIN)
                continue;
            if (js_resize_array(ctx, (void **)&join, sizeof(*join), &size_join, n_join + 1))
                goto done;
            join[n_join++] = (PkJoin){ gain, pair[i], 0 };
        }
        if (n_join == 0)
            break;
        qsort(join, n_join, sizeof(*join), pk_cmp_gain);
        n_join = min_int(n_join, min_int(PK_JOIN_BATCH, PK_MAX_PHRASE - w->n_phrase));
        for (i = 0; i < n_join; i++) {
            join[i].id = pk_new_phrase(s, join[i].pair >> 32, (uint32_t)join[i].pair, NULL);
            if (join[i].id < 0)
                goto done;
        }
        qsort(join, n_join, sizeof(*join), pk_cmp_pair);
        for (i = k = 0; i < n; i++) {
            seq[k] = seq[i];
            if (i + 1 < n && seq[i] >= 0 && seq[i + 1] >= 0) {
                PkJoin key = { 0, (uint64_t)seq[i] << 32 | seq[i + 1], 0 }, *hit = bsearch(&key, join, n_join, sizeof(*join), pk_cmp_pair);
                if (hit) {
                    seq[k] = hit->id;
                    i++;
                }
            }
            k++;
        }
        n = k;
    }
    /* a phrase left with few uses goes back to its parts, the last joined first */
    for (i = 0; i < n; i++) {
        if (seq[i] >= 0)
            w->phrase[seq[i]].count++;
    }
    room = PK_DICT_SIZE;
    for (i = 0; i < w->n_single; i++)
        room -= w->phrase[i].size;
    for (i = w->n_phrase - 1; i >= w->n_single; i--) {
        PkPhrase *p = &w->phrase[i];
        p->id = -1;
        /* the reader's lists of pieces and operands have 16-bit indices; the templates alone never fill them */
        if (p->count >= PK_LEAST_USES && room >= p->size) {
            room -= p->size;
            p->id = 0;
        } else {
            w->phrase[p->a].count += p->count;
            w->phrase[p->b].count += p->count;
        }
    }
    for (i = k = w->n_single; i < w->n_phrase; i++) {
        if (w->phrase[i].id >= 0)
            w->phrase[i].id = k++;
    }
    /* the instructions, in place */
    {
        int todo[2 * PK_PHRASE_LEN], n_todo = 0, skip = 0, at = 0, reg = 0;
        const PkTpl *tpl = NULL;

        for (i = j = 0; i < w->n_tok; i++) {
            PkTok t = w->tok[i];

            if (t.cls == PK_T_HEAD) {
                k = (int)t.raw < 0 ? -1 : w->tpl[t.raw].id;
                skip = k < 0 ? -1 : 0;
                t.cls = PK_SHAPE;
                t.sym = k < 0 ? PK_SHAPE_ESC : k;
                t.raw = 0;
                w->tok[j++] = t;
                continue;
            }
            if (t.cls != PK_T_INS) {
                /* the registers come first, in the order of the template's */
                bool open = t.cls == PK_REG && tpl && tpl->v[reg++] == PK_R_OPEN;
                if (!t.part || open || skip < 0)
                    w->tok[j++] = t;
                continue;
            }
            tpl = (int)t.raw < 0 ? NULL : &w->tpl[t.raw];
            reg = 0;
            if (skip > 0) { /* inside a phrase */
                skip--;
                continue;
            }
            if (n_todo == 0) {
                while (seq[at] == -2)
                    at++;
                todo[n_todo++] = seq[at++];
            }
            while (todo[n_todo - 1] >= 0 && w->phrase[todo[n_todo - 1]].id < 0) {
                const PkPhrase *p = &w->phrase[todo[--n_todo]];
                todo[n_todo++] = p->b;
                todo[n_todo++] = p->a;
            }
            k = todo[--n_todo];
            skip = k < 0 ? -1 : w->phrase[k].len - 1;
            t.cls = PK_PH;
            t.k1 = 0;
            t.sym = k < 0 ? PK_PH_ESC : w->phrase[k].id;
            t.raw = t.nraw = 0;
            w->tok[j++] = t;
        }
        w->n_tok = j;
    }
    rc = 0;
 done:
    js_free(ctx, seq);
    js_free(ctx, use);
    js_free(ctx, pair);
    js_free(ctx, join);
    return rc;
}

/* The dictionary: the templates in order, each opcode as its distance from the one before; then the phrases, as the instruction stream would
   write their templates. */
static int pk_write_dictionary(BCWriterState *s)
{
    PkWriter *w = s->pack;
    int i, k, m, n, op = 0, part[PK_PHRASE_LEN];

    for (i = 0; i < w->n_shape; i++) {
        for (k = 0; k < PK_SHAPE_N; k++)
            pk_num(s, PK_HEAD, k, w->tpl[w->shape[i]].v[k]);
        if ((i + 1) % PK_SHAPES == 0 || i + 1 == w->n_shape)
            pk_tok(s, PK_T_END);
    }
    for (i = n = 0; i < w->n_phrase; i++) {
        if (w->phrase[i].id < 0)
            continue;
        if (n % PK_UNITS == 0) {
            if (n > 0)
                pk_tok(s, PK_T_END);
            op = 0;
        }
        n++;
        if (i < w->n_single) {
            const PkTpl *t = &w->tpl[w->order[i]];
            const PkOp *o = &w->op[t->op];

            pk_put(s, PK_DOP, 0, (t->op - op) & 0xff);
            op = t->op;
            for (k = m = 0; k < o->n; k++) {
                if (o->kind[k] == 'r')
                    pk_put(s, PK_REG, o->slot + k, t->v[m++]);
            }
            for (k = 0; k < o->n; k++) {
                if (o->kind[k] == 'u')
                    pk_num(s, PK_SLOT, o->slot + k, t->v[m++]);
                else if (o->kind[k] == 'b')
                    pk_num(s, PK_KIND, o->slot + k, t->v[m++]);
                else if (o->kind[k] == 'i')
                    pk_num(s, PK_IMM8, o->slot + k, (int8_t)t->v[m++]);
            }
            if (m < t->n)
                pk_put(s, PK_POS, op, t->v[m]);
        } else {
            m = pk_phrase_parts(w, i, part);
            pk_put(s, PK_DLEN, 0, m);
            for (k = 0; k < m; k++)
                pk_put(s, PK_PH, 0, part[k]);
        }
    }
    if (n > 0)
        pk_tok(s, PK_T_END);
    return w->error ? -1 : 0;
}

JS_RARE_BEGIN
static PkWriter *pk_writer_new(JSContext *ctx)
{
    PkWriter *w = js_mallocz(ctx, sizeof(*w));

    if (w)
        pk_op_init(w->op);
    return w;
}

static void pk_writer_free(JSContext *ctx, PkWriter *w)
{
    if (!w)
        return;
    js_free(ctx, w->tok);
    js_free(ctx, w->side);
    js_free(ctx, w->text);
    js_free(ctx, w->hot);
    js_free(ctx, w->tab);
    js_free(ctx, w->sym);
    js_free(ctx, w->code);
    js_free(ctx, w->len);
    js_free(ctx, w->tpl);
    js_free(ctx, w->order);
    js_free(ctx, w->shape);
    js_free(ctx, w->phrase);
    js_free(ctx, w);
}

/* The whole file: replaces s->dbuf, which holds the plain bytes of the object. */
static int pk_write_file(BCWriterState *s)
{
    JSContext *ctx = s->ctx;
    PkWriter *w = s->pack;
    int n_object, n_dict, n_phrase = 0, i, k, n_groups = (s->idx_to_atom_count + PK_GROUP - 1) / PK_GROUP, at;
    DynBuf out, sec, groups, dict;
    PkBits b;
    PkTok *t;
    uint32_t last;

    js_dbuf_init(ctx, &out);
    js_dbuf_init(ctx, &sec);
    js_dbuf_init(ctx, &groups);
    js_dbuf_init(ctx, &dict);
    t = pk_tok(s, PK_T_BYTES); /* what follows the last function */
    t->k1 = s->pack_done;
    t->raw = s->dbuf.size - s->pack_done;
    if (w->error || pk_make_phrases(s))
        goto fail;
    n_object = w->n_tok;
    if (pk_write_dictionary(s))
        goto fail;
    n_dict = w->n_tok;
    if (pk_make_text(s))
        goto fail;
    for (i = 0; i < n_groups; i++) {
        if (pk_write_strings(s, i * PK_GROUP))
            goto fail;
    }
    if (w->error || pk_make_hot(s) || pk_make_tables(s))
        goto fail;

    /* the tables and the hot atoms */
    b = (PkBits){ &sec, 0, 0 };
    for (i = 0, last = 0; i < w->n_hot; i++) {
        pk_leb(&b, w->hot[i] - last);
        last = w->hot[i];
    }
    for (i = 0; i < w->n_text; i++) {
        pk_bits(&b, w->join[i][0], PK_TEXT_BITS);
        pk_bits(&b, w->join[i][1], PK_TEXT_BITS);
    }
    for (i = 0, last = 0; i < w->n_tab; i++) {
        const PkCode *c = &w->tab[i];
        int prev = 0, size = 0, longest = 0;

        pk_leb(&b, c->key - last);
        last = c->key;
        pk_leb(&b, c->n);
        /* how many bits the list has, and the longest code: the reader makes the table when a symbol is first read with it */
        for (k = c->first; k < c->first + c->n; k++) {
            int gap = w->sym[k] - prev;
            prev = w->sym[k];
            do {
                size += 3;
                gap >>= 2;
            } while (gap);
            size += 4;
            longest = max_int(longest, w->len[k]);
        }
        prev = 0;
        pk_leb(&b, size << 4 | longest);
        for (k = c->first; k < c->first + c->n; k++) {
            int gap = w->sym[k] - prev;
            prev = w->sym[k];
            for (;;) {
                pk_bits(&b, (gap & 3) | (gap > 3 ? 4 : 0), 3);
                gap >>= 2;
                if (!gap)
                    break;
            }
            pk_bits(&b, w->len[k], 4);
        }
    }
    pk_align(&b);

    dbuf_putc(&out, BC_VERSION);
    dbuf_put_u32(&out, 0);
    dbuf_put_leb128(&out, PK_MARK);
    dbuf_put_leb128(&out, (uint32_t)s->idx_to_atom_count << 1 | s->allow_debug);
    dbuf_put_leb128(&out, w->n_hot);
    dbuf_put_leb128(&out, w->n_text);
    dbuf_put_leb128(&out, w->n_tab);
    dbuf_put_leb128(&out, w->n_shape);
    dbuf_put_leb128(&out, w->n_single);
    for (i = w->n_single; i < w->n_phrase; i++)
        n_phrase += w->phrase[i].id >= 0;
    dbuf_put_leb128(&out, n_phrase);
    dbuf_put_leb128(&out, sec.size);
    dbuf_put(&out, sec.buf, sec.size);
    for (at = n_object; at < n_dict;) {
        size_t start = dict.size;
        at = pk_emit(s, at, n_dict, &dict);
        if (at < 0)
            goto fail;
        dbuf_put_leb128(&out, dict.size - start);
    }
    dbuf_put(&out, dict.buf, dict.size);
    for (i = 0, at = n_dict; i < n_groups; i++) {
        size_t start = groups.size;
        at = pk_emit(s, at, w->n_tok, &groups);
        if (at < 0)
            goto fail;
        dbuf_put_leb128(&out, groups.size - start);
    }
    dbuf_put(&out, groups.buf, groups.size);
    if (pk_emit(s, 0, n_object, &out) < 0)
        goto fail;
    for (i = 0; i < PK_PADDING; i++)
        dbuf_putc(&out, 0);
    if (dbuf_error(&out) || dbuf_error(&sec) || dbuf_error(&groups) || dbuf_error(&dict) || s->dbuf.error)
        goto fail;
    dbuf_free(&sec);
    dbuf_free(&groups);
    dbuf_free(&dict);
    dbuf_free(&s->dbuf);
    s->dbuf = out;
    return 0;
 fail:
    if (!JS_HasException(ctx))
        JS_ThrowInternalError(ctx, "bytecode cannot be packed");
    dbuf_free(&out);
    dbuf_free(&sec);
    dbuf_free(&groups);
    dbuf_free(&dict);
    return -1;
}

/*---------------------------------------------------------------- reader */

typedef struct PkTable {
    uint32_t first;               /* in BCPack.entry; 0 until the table is made, where there is one PK_ENTRY_ESC of no bits */
    uint16_t mask;
    uint16_t up;                  /* the class's table, where escaped symbols are; the table itself if it is that */
} PkTable;

/* Where the file has the list of a table's symbols, and what there is room for. */
typedef struct PkTableList {
    uint32_t bit, size;           /* from BCPack.file on, in bits */
    uint32_t first;
    uint16_t n;
    uint8_t bits;
} PkTableList;

/* a template as it is in the file */
typedef struct PkForm {
    uint8_t op;
    uint8_t pos;                  /* the positions the instruction has, as in PK_POS */
    int16_t v[PK_FORM_N];         /* of an operand that is a register, its symbol; or its value; or nothing if it is open */
    bool ready;                   /* the rest is set, too */
    uint8_t flags;                /* PK_UF_* */
    uint16_t need;                /* what its slots ask for, in BCPack.need */
} PkForm;

enum {
    PK_UF_ARGS = 1, PK_UF_CAPTURE = 2, PK_UF_COLD = 4, PK_UF_LIGHT_UNSAFE = 8, PK_UF_APPLY_ARGS = 16,
    PK_UF_KEEP = 32,              /* the next base is a distance from this one */
};

/* A phrase, or a single template, as the reader uses it. Its bytes are written in pieces of at most eight, none of which ends within a register
   or a site: `image`, plus the base in the bytes `near` names, plus the number of the next site in those `site` names. The registers in the
   image are distances from the base (they may be negative) or numbers, times the size of a register; the open operands are zeros. Everything
   is relative to the base the phrase begins with. `check` is four numbers of 16 bits, whose top bits are set by a register that is out of
   range (PK_CHECK_BASE): the highest register by distance; 0x7fff less the lowest; 0x7ff0 plus the highest in an operand of one byte; the
   highest by number. */
typedef struct PkUnit {
    uint64_t check;
    uint64_t image;               /* the first piece */
    uint8_t near, site;
    uint8_t step : 4;
    uint8_t n : 4;                /* instructions */
    uint8_t n_piece : 4;          /* the others, in BCPack.piece from `piece`; the first there is nothing if there are none */
    uint8_t n_site : 4;
    uint16_t piece;
    uint16_t open;                /* the open operands, in BCPack.open, and behind them the positions */
    uint16_t need;                /* what its slots ask for, in BCPack.need */
    uint16_t base;                /* the next base, times the size of a register */
    uint8_t n_open;
    uint8_t n_pos;
    uint8_t len;                  /* bytes of its instructions */
    uint8_t flags;
} PkUnit;

typedef struct PkPiece {
    uint64_t image;
    uint8_t near, site, step;
} PkPiece;

/* an open operand, or a position */
typedef struct PkOpen {
    uint8_t kind : 4;
    uint8_t ins : 4;              /* the number of the instruction in the phrase; for a register, PK_OR_* */
    uint8_t at;                   /* the operand, or for a position its place: pk_pos_offset */
    uint16_t tab;                 /* its symbol's table; for PK_O_BASE, what to add to the phrase's base */
} PkOpen;
/* PK_O_REG: a register; PK_O_REGN: one by its number; PK_O_BASE is no operand, but the base of the registers after it */
enum { PK_O_ATOM, PK_O_POS, PK_O_CONST, PK_O_BRANCH, PK_O_BRANCH8, PK_O_IMM, PK_O_CLOSURE, PK_O_LINE, PK_O_REG, PK_O_REGN, PK_O_BASE };
enum { PK_OR_NARROW = 1, PK_OR_BASE = 2 /* the next base */, PK_OR_NUMBER = 4 /* PK_O_BASE: instead of the phrase's */ };

JS_RARE_END

#define PK_CHECK_BASE (((uint64_t)1 << 32) - ((uint64_t)1 << 16) + 1)

/* The least counts a function has to have for an instruction's slots to be in range: of arguments, variables, closure slots and registers, 16
   bits each from the lowest; and the highest variable it names, or -1. */
typedef struct PkNeed {
    uint64_t count;
    int var_hi;
} PkNeed;
#define PK_TOP_BITS 0x8000800080008000u

#define PK_NO_SHAPE 0xffff
#define PK_NO_PART  0xffff

struct BCPack {
    PkTable *tab;
    PkTableList *list;
    const uint8_t *file, *file_end; /* without the checksums, which begin there */
    uint8_t *checked;             /* a bit for each block of the file that has been found as it was written; NULL: not to be checked */
    bool bad;                     /* a table could not be made: what was read since is not to be used */
    uint16_t *entry;              /* symbol << 4 | code length, by the next bits */
    uint32_t ph[1 << PK_MAX_BITS]; /* the phrases' table: the symbol, and the code's length above PK_SYM_BITS bits */
    uint64_t text[256 + PK_MAX_TEXT]; /* the pieces of text */
    uint8_t text_len[256 + PK_MAX_TEXT];
    int n_text;
    uint32_t ph_mask;
    PkUnit *unit;
    PkPiece *piece;
    PkOpen *open;
    int n_piece, size_piece, n_open, size_open;
    uint64_t spread[256];         /* a byte of one for each bit */
    PkNeed *need;                 /* the first is of the units without slots */
    int n_need, size_need;
    uint16_t need_hash[1024];     /* its place, or 0 */
    PkForm *form;                 /* of the templates */
    int n_single;                 /* templates */
    uint16_t (*part)[PK_PHRASE_LEN]; /* the templates of each phrase; the first is PK_NO_PART if it is not read yet */
    uint32_t *dict;               /* offset of each group of the dictionary, and of the end: units are made when first used */
    uint8_t (*offset)[PK_PHRASE_LEN]; /* of the instructions of each phrase */
    int n_phrase;                 /* with the templates */
    uint16_t (*shape)[PK_SHAPE_N]; /* the first number is PK_NO_SHAPE in a group not read yet */
    int n_shape;
    uint32_t *hot;
    int n_hot;
    int atom_bits;
    bool positions;
    uint32_t *group;              /* offset of each group of atoms, and of the end */
    uint16_t base[PK_CLASSES];
    uint16_t *ctx1;               /* the table of every context: its own or the class's */
    PkOp op[256];
};

typedef struct PkReader {
    uint64_t w;                   /* the next bits, at least 57 after pk_fill */
    size_t bit;                   /* the place of the first of them, from p */
    const uint8_t *p;
    size_t last;                  /* of the bytes from p, where the file's last eight begin */
    const BCPack *k;
    const uint16_t *entry;        /* k->entry */
} PkReader;

static void pk_free(JSRuntime *rt, BCPack *k)
{
    if (!k)
        return;
    js_free_rt(rt, k->tab);
    js_free_rt(rt, k->list);
    js_free_rt(rt, k->checked);
    js_free_rt(rt, k->entry);
    js_free_rt(rt, k->unit);
    js_free_rt(rt, k->piece);
    js_free_rt(rt, k->open);
    js_free_rt(rt, k->form);
    js_free_rt(rt, k->offset);
    js_free_rt(rt, k->shape);
    js_free_rt(rt, k->dict);
    js_free_rt(rt, k->part);
    js_free_rt(rt, k->need);
    js_free_rt(rt, k->hot);
    js_free_rt(rt, k->group);
    js_free_rt(rt, k->ctx1);
    js_free_rt(rt, k);
}

/* at least 57 bits. In a damaged file they may be any, but never from outside it. */
static inline __attribute__((always_inline)) void pk_fill(PkReader *r)
{
    size_t at = r->bit >> 3;

    r->w = get_u64(r->p + (at < r->last ? at : r->last)) >> (r->bit & 7);
}

static inline __attribute__((always_inline)) uint32_t pk_raw(PkReader *r, int n)
{
    uint32_t v = (uint32_t)(r->w & (((uint64_t)1 << n) - 1));
    r->w >>= n;
    r->bit += n;
    return v;
}

static void pk_open(PkReader *r, const BCPack *k, const uint8_t *p, const uint8_t *end)
{
    /* the file has more than eight bytes before `p` */
    r->bit = 0;
    if (end - p < 8) {
        r->bit = (p - (end - 8)) * 8;
        p = end - 8;
    }
    r->p = p;
    r->last = end - p - 8;
    r->k = k;
    r->entry = k->entry;
    pk_fill(r);
}

/* the byte behind the last bit read */
static const uint8_t *pk_close(const PkReader *r)
{
    return r->p + ((r->bit + 7) >> 3);
}

static no_inline void pk_make_table(BCPack *k, int i);

/* the next symbol of a class with a table `t` */
static inline __attribute__((always_inline)) int pk_code(PkReader *r, const PkTable *t)
{
    const uint16_t *entry = r->entry;
    unsigned e;

again:
    e = entry[t->first + (r->w & t->mask)];
    r->w >>= e & 15;
    r->bit += e & 15;
    if (unlikely((e >> 4) == PK_ENTRY_ESC)) {
        const PkTable *up = &r->k->tab[t->up];
        if (t->first == 0) {
            pk_make_table((BCPack *)r->k, t - r->k->tab);
            goto again;
        }
        if (up == t)
            return pk_raw(r, PK_SYM_BITS);
        if (up->first == 0)
            pk_make_table((BCPack *)r->k, t->up);
        e = entry[up->first + (r->w & up->mask)];
        r->w >>= e & 15;
        r->bit += e & 15;
        if ((e >> 4) == PK_ENTRY_ESC)
            return pk_raw(r, PK_SYM_BITS);
    }
    return e >> 4;
}

/* a symbol of any class but the phrases: at most 32 bits */
static inline __attribute__((always_inline)) int pk_sym1(PkReader *r, int cls, int c1)
{
    const BCPack *k = r->k;
    return pk_code(r, &k->tab[k->ctx1[k->base[cls] + c1]]);
}

/* a phrase: at most 11 + 13 bits */
static inline __attribute__((always_inline)) int pk_phrase(PkReader *r)
{
    const BCPack *k = r->k;
    uint32_t e = k->ph[r->w & k->ph_mask];
    int n = e >> PK_SYM_BITS;

    r->w >>= n;
    r->bit += n;
    e &= PK_MAX_SYM - 1;
    return likely(e != PK_ESC) ? e : pk_raw(r, PK_SYM_BITS);
}

/* as pk_fill, for what is stored with its last byte first: `p` is behind its first byte, and `last` is how many are before that */
static inline __attribute__((always_inline)) void pk_fill_back(PkReader *r)
{
    size_t at = r->bit >> 3;

    r->w = bswap64(get_u64(r->p - 8 - (at < r->last ? at : r->last))) >> (r->bit & 7);
}

static void pk_open_back(PkReader *r, const BCPack *k, const uint8_t *start, const uint8_t *end)
{
    r->bit = 0;
    r->p = end;
    r->last = end - start - 8; /* the file has more than eight bytes before any function */
    r->k = k;
    r->entry = k->entry;
}

/* the number a symbol starts */
static inline __attribute__((always_inline)) int64_t pk_number1(PkReader *r, int sym, const bool back)
{
    int n;
    int64_t a;

    if (likely(sym < PK_N_BIG))
        return sym + PK_N_MIN;
    n = (sym - PK_N_BIG) >> 1;
    if (unlikely(n < 1 || n > 32))
        return INT64_MIN;
    if (back)
        pk_fill_back(r);
    else
        pk_fill(r);
    a = (int64_t)1 << (n - 1);
    a |= pk_raw(r, n - 1);
    return (sym - PK_N_BIG) & 1 ? -a - 1 : a;
}

static inline __attribute__((always_inline)) int64_t pk_number(PkReader *r, int sym)
{
    return pk_number1(r, sym, false);
}

static int64_t pk_get_num(PkReader *r, int cls, int c1)
{
    pk_fill(r);
    return pk_number(r, pk_sym1(r, cls, c1));
}

static int pk_error(JSContext *ctx)
{
    if (!JS_HasException(ctx))
        JS_ThrowSyntaxError(ctx, "invalid packed bytecode");
    return -1;
}

/* the least counts under which regvm_slot_operands_ok accepts the instruction */
static bool pk_need(PkNeed *need, int op, const int32_t *ops, int n)
{
    JSFunctionBytecode *b;
    uint64_t mem[(sizeof(*b) + 7) / 8];
    int c, i, k;

    memset(mem, 0, sizeof(mem));
    b = (JSFunctionBytecode *)mem;
    need->count = 0;
    b->arg_count = b->var_count = b->var_ref_count = UINT16_MAX;
    b->regvm_reg_count = REGVM_FRAME_REG_MAX;
    if (!regvm_slot_operands_ok(b, op, ops))
        return false;
    need->var_hi = regvm_var_slot_hi(op, ops);
    for (c = 0; c < 4; c++) {
        uint32_t least = UINT32_MAX;
        for (i = -1; i < n; i++) {
            /* a slot is an operand or part of the opcode, and may stand for itself and the next one */
            for (k = i < 0 ? 0 : 1; k <= (i < 0 ? 5 : 2); k++) {
                uint32_t v = (i < 0 ? 0 : (uint32_t)ops[i]) + k;
                if (v >= least || v > (c == 3 ? REGVM_FRAME_REG_MAX : UINT16_MAX))
                    continue;
                if (c == 0)
                    b->arg_count = v;
                else if (c == 1)
                    b->var_count = v;
                else if (c == 2)
                    b->var_ref_count = v;
                else
                    b->regvm_reg_count = v;
                if (regvm_slot_operands_ok(b, op, ops))
                    least = v;
            }
        }
        b->arg_count = b->var_count = b->var_ref_count = UINT16_MAX;
        b->regvm_reg_count = REGVM_FRAME_REG_MAX;
        if (least > 0x7fff)
            return false;
        need->count |= (uint64_t)least << (16 * c);
    }
    return true;
}

/* what the opcode and its fixed operands say about the function */
static int pk_op_flags(const PkOp *o, int op, const int32_t *ops)
{
    int f = 0;

    if (o->args) {
        if (regvm_op_writes_args(op))
            f |= PK_UF_ARGS;
        else if (op == ROP_make_local_ref ? ops[4] == 1 : ops[1] == OP_SPECIAL_OBJECT_MAPPED_ARGUMENTS)
            f |= PK_UF_ARGS | PK_UF_CAPTURE;
    }
#if QJS_REGVM_THREAD
    if (!regvm_is_threaded[op])
        f |= PK_UF_COLD;
#endif
    /* as regvm_code_light_safe: two kinds of special_object are safe */
    if (op == ROP_special_object ? ops[1] != OP_SPECIAL_OBJECT_THIS_FUNC && ops[1] != OP_SPECIAL_OBJECT_HOME_OBJECT : o->light_unsafe)
        f |= PK_UF_LIGHT_UNSAFE;
    if (op == ROP_apply_arguments)
        f |= PK_UF_APPLY_ARGS;
    return f;
}

/* the state of pk_make_unit */
typedef struct PkBuild {
    JSContext *ctx;
    BCPack *k;
    PkUnit *u;
    uint64_t image;
    uint8_t near, site;
    int start, at;                /* of the piece, and of the next byte */
    bool overflow;                /* the lists are full */
} PkBuild;

static int pk_end_piece(PkBuild *w, int at)
{
    BCPack *k = w->k;

    if (w->u->step == 0) {
        w->u->image = w->image;
        w->u->near = w->near;
        w->u->site = w->site;
        w->u->step = at - w->start;
    } else {
        PkPiece *p;
        if (k->n_piece >= UINT16_MAX) {
            w->overflow = true;
        } else {
            if (js_resize_array(w->ctx, (void **)&k->piece, sizeof(*k->piece), &k->size_piece, k->n_piece + 1))
                return -1;
            p = &k->piece[k->n_piece++];
            p->image = w->image;
            p->near = w->near;
            p->site = w->site;
            p->step = at - w->start;
            w->u->n_piece++;
        }
    }
    w->image = 0;
    w->near = w->site = 0;
    w->start = at;
    return 0;
}

/* `size` bytes: a register or a site if `whole`, which has to be in one piece */
static inline int pk_add_bytes(PkBuild *w, int64_t v, int size, bool whole)
{
    int at = w->at;

    w->at += size;
    if (w->at - w->start > 8) {
        if (whole) {
            if (pk_end_piece(w, at))
                return -1;
        } else {
            int n = w->start + 8 - at;
            if (n > 0)
                w->image += (v & (((uint64_t)1 << (8 * n)) - 1)) << (8 * (at - w->start));
            if (pk_end_piece(w, at + n))
                return -1;
            if (n < size)
                w->image = (uint64_t)v >> (8 * n) & (((uint64_t)1 << (8 * (size - n))) - 1);
            return 0;
        }
    }
    w->image += (whole ? (uint64_t)v : v & (((uint64_t)1 << (8 * size)) - 1)) << (8 * (at - w->start));
    return 0;
}

static int pk_add_open(PkBuild *w, int kind, int ins, int at, int cls, int c1)
{
    BCPack *k = w->k;
    PkOpen *o;

    if (k->n_open >= UINT16_MAX) {
        w->overflow = true;
        return 0;
    }
    if (js_resize_array(w->ctx, (void **)&k->open, sizeof(*k->open), &k->size_open, k->n_open + 1))
        return -1;
    o = &k->open[k->n_open++];
    o->kind = kind;
    o->ins = ins;
    o->at = at;
    o->tab = k->ctx1[k->base[cls] + c1];
    w->u->n_open++;
    return 0;
}

/* the place of `need` in BCPack.need, or -1 */
static int pk_add_need(JSContext *ctx, BCPack *k, const PkNeed *need)
{
    uint32_t h;

    if (need->count == 0 && need->var_hi < 0)
        return 0;
    for (h = (uint32_t)((need->count + need->var_hi) * 0x9E3779B97F4A7C15u >> 54); k->need_hash[h]; h = (h + 1) % countof(k->need_hash)) {
        const PkNeed *a = &k->need[k->need_hash[h]];
        if (a->count == need->count && a->var_hi == need->var_hi)
            return k->need_hash[h];
    }
    if (k->n_need > UINT16_MAX || js_resize_array(ctx, (void **)&k->need, sizeof(*k->need), &k->size_need, k->n_need + 1))
        return -1;
    k->need[k->n_need] = *need;
    /* one entry has to stay empty; what comes later is not looked up */
    if (k->n_need < (int)countof(k->need_hash) * 3 / 4)
        k->need_hash[h] = k->n_need;
    return k->n_need++;
}

/* Make BCPack.unit[i] of `n` templates that are ready, with `positions` also the list of its positions. */
static int pk_make_unit(JSContext *ctx, BCPack *k, int i, const uint16_t *part, int n, bool positions)
{
    PkUnit *u = &k->unit[i];
    PkBuild build = { ctx, k, u }, *w = &build;
    int t, m, max = -128, min = 127, max8 = -0x7000, number = 0; /* without any, out of the way of the checks */
    int base = 0, n_site = 0;
    bool near = true;             /* `base` is a distance */
    unsigned flags = 0;
    bool open_base = false, merge = false;
    int from = 0;                 /* what the reader has as the base of open registers: PK_O_BASE */
    bool from_near = true;

    memset(u, 0, sizeof(*u));
    u->piece = k->n_piece;
    u->open = k->n_open;
    u->n = n;
    for (t = 0; t < n; t++) {
        const PkForm *f = &k->form[part[t]];
        const PkOp *o = &k->op[f->op];
        int first = w->at, next = base, kind = -1, at;
        bool next_near = near;

        flags |= f->flags;
        if (f->need) {
            if (u->need && u->need != f->need)
                merge = true;
            u->need = f->need;
        }
        if (open_base)
            return -1;
        /* the open registers' symbols come before all others */
        for (m = 0, at = w->at + 1; m < o->n; at += o->size[m++]) {
            if (o->kind[m] != 'r' || f->v[m] < PK_R_OTHER)
                continue;
            if (f->v[m] == PK_R_OPEN && (base != from || near != from_near)) {
                from = base;
                from_near = near;
                if (pk_add_open(w, PK_O_BASE, near ? 0 : PK_OR_NUMBER, 0, PK_REGN, 0))
                    return -1;
                k->open[k->n_open - 1].tab = base * (int)sizeof(JSValue);
            }
            if (m == 0)
                open_base = true;
            if (f->v[m] == PK_R_OPEN ?
                pk_add_open(w, PK_O_REG, (o->narrow ? PK_OR_NARROW : 0) | (m == 0 ? PK_OR_BASE : 0), at, PK_REG, o->slot + m) :
                pk_add_open(w, PK_O_REGN, (o->narrow ? PK_OR_NARROW : 0) | (m == 0 ? PK_OR_BASE : 0), at, PK_REGN, 0))
                return -1;
        }
        if (pk_add_bytes(w, f->op, 1, false))
            return -1;
        for (m = 0; m < o->n; m++) {
            int size = o->size[m], at = w->at, rc;

            switch (o->kind[m]) {
            case 'r': {
                bool dist = f->v[m] < PK_R_NUMBER && near;
                int reg;

                if (f->v[m] >= PK_R_OTHER) {
                    rc = pk_add_bytes(w, 0, size, false);
                    break;
                }
                reg = f->v[m] >= PK_R_NUMBER ? f->v[m] - PK_R_NUMBER : base + f->v[m] - PK_R_NEAR;

                if (dist) {
                    max = max_int(max, reg);
                    min = min_int(min, reg);
                    if (o->narrow)
                        max8 = max_int(max8, reg);
                } else {
                    if (reg < 0 || (o->narrow && reg >= REGVM_NARROW_REG_MAX))
                        return -1;
                    number = max_int(number, reg);
                }
                if (m == 0) {
                    next = reg;
                    next_near = dist;
                }
                rc = pk_add_bytes(w, reg * (int)sizeof(JSValue), size, true);
                if (dist)
                    w->near |= 1 << (at - w->start);
                break;
            }
            case 's':
                rc = pk_add_bytes(w, n_site++, size, true);
                w->site |= 1 << (at - w->start);
                break;
            case 'u':
            case 'b':
            case 'i':
                if (o->kind[m] == 'b')
                    kind = f->v[m];
                rc = pk_add_bytes(w, f->v[m], size, false);
                break;
            case 'c':
                if (!((f->op == ROP_load_const || f->op == ROP_binary_cpool) && kind == REG_CONST_ATOM)) {
                    rc = pk_add_open(w, f->op == ROP_make_closure ? PK_O_CLOSURE : PK_O_CONST, t, at, PK_CONST, o->slot + m) ||
                        pk_add_bytes(w, 0, size, false);
                    break;
                }
                /* fall through */
            case 'a':
                rc = pk_add_open(w, PK_O_ATOM, t, at, PK_ATOM, f->op) || pk_add_bytes(w, 0, size, false);
                break;
            case 'I':
                rc = pk_add_open(w, PK_O_IMM, t, at, PK_IMM32, o->slot + m) || pk_add_bytes(w, 0, size, false);
                break;
            case 't':
                rc = pk_add_open(w, o->narrow ? PK_O_BRANCH8 : PK_O_BRANCH, t, at, PK_BRANCH, f->op) || pk_add_bytes(w, 0, size, false);
                break;
            default:
                rc = -1;
                break;
            }
            if (rc)
                return -1;
        }
        base = next;
        near = next_near;
        k->offset[i][t] = first;
    }
    m = u->n_open;
    for (t = 0; t < n && positions; t++) {
        const PkForm *f = &k->form[part[t]];
        int j;

        for (j = 0; f->pos >> (2 * j); j++) {
            int has = f->pos >> (2 * j) & 3;
            if (has && pk_add_open(w, has == 1 ? PK_O_POS : PK_O_LINE, t, k->offset[i][t] + pk_pos_offset(j), PK_COL, f->op))
                return -1;
        }
    }
    u->n_pos = u->n_open - m;
    u->n_open = m;
    if (pk_end_piece(w, w->at))
        return -1;
    if (w->overflow || n_site > 15 || w->at > PK_PHRASE_SIZE)
        return -1;
    u->len = w->at;
    u->n_site = n_site;
    if (u->n_piece == 0)
        u->piece = 0;
    if (merge) {
        PkNeed need = { 0, -1 };
        for (t = 0; t < n; t++) {
            const PkNeed *a = &k->need[k->form[part[t]].need];
            uint64_t have = need.count;
            need.count = 0;
            for (m = 0; m < 64; m += 16)
                need.count |= (uint64_t)max_int(have >> m & 0xffff, a->count >> m & 0xffff) << m;
            need.var_hi = max_int(need.var_hi, a->var_hi);
        }
        m = pk_add_need(ctx, k, &need);
        if (m < 0)
            return -1;
        u->need = m;
    }
    u->base = base * (int)sizeof(JSValue);
    u->flags = near ? flags | PK_UF_KEEP : flags;
    u->check = (uint64_t)max + ((uint64_t)(0x7fff - min) << 16) + ((uint64_t)(0x8000 - REGVM_NARROW_REG_MAX + max8) << 32) + ((uint64_t)number << 48);
    return 0;
}

/* Whether the file is as it was written from `from` to `to`; an error if not, or if a table is bad. A block is only looked at once, so what is
   never read costs nothing. */
static no_inline int pk_check_blocks(BCReaderState *s, const uint8_t *from, const uint8_t *to)
{
    BCPack *k = s->pack;
    size_t i, end;

    if (k->checked && to > from) {
        end = (to - 1 - s->file_start) / BC_BLOCK_SIZE;
        for (i = (from - s->file_start) / BC_BLOCK_SIZE; i <= end; i++) {
            const uint8_t *p = s->file_start + i * BC_BLOCK_SIZE;

            if (k->checked[i >> 3] >> (i & 7) & 1)
                continue;
            if (get_u32(s->file_end + 4 * i) != bc_csum_block(p, s->file_end, i)) {
                JS_ThrowSyntaxError(s->ctx, "checksum error");
                return -1;
            }
            k->checked[i >> 3] |= 1 << (i & 7);
        }
    }
    return k->bad ? pk_error(s->ctx) : 0;
}

static inline int pk_check(BCReaderState *s, const uint8_t *from, const uint8_t *to)
{
    const BCPack *k = s->pack;
    size_t i = (size_t)(from - s->file_start) / BC_BLOCK_SIZE;

    /* mostly within one block that was checked before */
    if (likely(k->checked && !k->bad && to > from && i == (size_t)(to - 1 - s->file_start) / BC_BLOCK_SIZE && k->checked[i >> 3] >> (i & 7) & 1))
        return 0;
    return pk_check_blocks(s, from, to);
}

/* Read a group of function shapes. */
static no_inline int pk_load_shapes(BCReaderState *s, int g)
{
    BCPack *k = s->pack;
    PkReader r;
    int i, m, n = min_int(k->n_shape, (g + 1) * PK_SHAPES);

    if (pk_check(s, s->file_start + k->dict[g], s->file_start + k->dict[g + 1]))
        return -1;
    pk_open(&r, k, s->file_start + k->dict[g], s->file_end);
    for (i = g * PK_SHAPES; i < n; i++) {
        for (m = 0; m < PK_SHAPE_N; m++) {
            int64_t v = pk_get_num(&r, PK_HEAD, m);
            if (v < 0 || v >= (m == 0 ? PK_NO_SHAPE : 0x10000))
                return pk_error(s->ctx);
            k->shape[i][m] = v;
        }
    }
    return pk_close(&r) == s->file_start + k->dict[g + 1] && !k->bad ? 0 : pk_error(s->ctx);
}

/* Read the group of the dictionary that has entry `sym`. */
static int pk_load_group(BCReaderState *s, int sym)
{
    BCPack *k = s->pack;
    PkReader r;
    int g = sym / PK_UNITS, i = g * PK_UNITS, n = min_int(k->n_phrase, i + PK_UNITS), at = PK_DICT_GROUPS(k->n_shape, 0) + g, op = 0;

    if (pk_check(s, s->file_start + k->dict[at], s->file_start + k->dict[at + 1]))
        return -1;
    pk_open(&r, k, s->file_start + k->dict[at], s->file_end);
    for (; i < n; i++) {
        int m, c;

        if (i < k->n_single) {
            PkForm *f = &k->form[i];
            const PkOp *o;

            pk_fill(&r);
            op = (op + pk_sym1(&r, PK_DOP, 0)) & 0xff;
            if ((o = &k->op[op])->n == 0xff || o->odd)
                return -1;
            f->op = op;
            for (m = 0; m < o->n; m++) {
                if (o->kind[m] != 'r')
                    continue;
                pk_fill(&r);
                c = pk_sym1(&r, PK_REG, o->slot + m);
                if (c > PK_R_OPEN)
                    return -1;
                f->v[m] = c;
            }
            for (m = 0; m < o->n; m++) {
                int64_t v;
                switch (o->kind[m]) {
                case 'u':
                    v = pk_get_num(&r, PK_SLOT, o->slot + m);
                    if (v < 0 || v > PK_MAX_SLOT)
                        return -1;
                    f->v[m] = v;
                    break;
                case 'b':
                    v = pk_get_num(&r, PK_KIND, o->slot + m);
                    if (v < 0 || v > 255)
                        return -1;
                    f->v[m] = v;
                    break;
                case 'i':
                    v = pk_get_num(&r, PK_IMM8, o->slot + m);
                    if (v < -128 || v > 127)
                        return -1;
                    f->v[m] = v;
                    break;
                }
            }
            if (k->positions && !o->unobserved) {
                pk_fill(&r);
                c = pk_sym1(&r, PK_POS, op);
                if (!pk_pos_ok(c, o->n_pos))
                    return -1;
                f->pos = c;
            }
        } else {
            uint16_t *part = k->part[i - k->n_single];
            int len;

            pk_fill(&r);
            len = pk_sym1(&r, PK_DLEN, 0);
            if (len < 1 || len > PK_PHRASE_LEN)
                return -1;
            for (m = 0; m < PK_PHRASE_LEN; m++) {
                part[m] = PK_NO_PART;
                if (m < len) {
                    pk_fill(&r);
                    c = pk_phrase(&r);
                    if (c >= k->n_single)
                        return -1;
                    part[m] = c;
                }
            }
        }
    }
    return pk_close(&r) == s->file_start + k->dict[at + 1] && !k->bad ? 0 : -1;
}

/* Set what a template says about the function it is in. */
static int pk_ready_form(BCReaderState *s, int i)
{
    BCPack *k = s->pack;
    PkForm *f = &k->form[i];
    const PkOp *o;
    int32_t ops[10] = { 0 };
    PkNeed need;
    int m;

    if (f->ready)
        return 0;
    if (f->op == 0 && pk_load_group(s, i))
        return -1;
    o = &k->op[f->op];
    for (m = 0; m < o->n; m++) {
        if (o->kind[m] == 'u' || o->kind[m] == 'b')
            ops[m] = f->v[m];
        else if (o->kind[m] == 'i')
            ops[m] = (uint8_t)f->v[m];
    }
    if (f->op == ROP_load_const && ops[1] != REG_CONST_CPOOL && ops[1] != REG_CONST_ATOM)
        return -1;
    f->flags = pk_op_flags(o, f->op, ops);
    if (o->check) {
        if (!pk_need(&need, f->op, ops, o->n) || (m = pk_add_need(s->ctx, k, &need)) < 0)
            return -1;
        f->need = m;
    }
    f->ready = true;
    return 0;
}

static int pk_make_one(BCReaderState *s, int sym)
{
    BCPack *k = s->pack;
    uint16_t self = sym;
    const uint16_t *part = &self;
    int m, n = 1;

    if (sym >= k->n_single) {
        part = k->part[sym - k->n_single];
        if (part[0] == PK_NO_PART && pk_load_group(s, sym))
            return -1;
        while (n < PK_PHRASE_LEN && part[n] != PK_NO_PART)
            n++;
    }
    for (m = 0; m < n; m++) {
        if (pk_ready_form(s, part[m]))
            return -1;
    }
    if (!pk_make_unit(s->ctx, k, sym, part, n, !s->lazy_src))
        return 0;
    memset(&k->unit[sym], 0, sizeof(k->unit[sym]));
    return -1;
}

/* Make unit `sym`, when it is first used. If all functions are read now, make all: in their order that takes half the time. */
static no_inline int pk_load_unit(BCReaderState *s, int sym)
{
    BCPack *k = s->pack;
    int i;

    if (s->lazy_src)
        return pk_make_one(s, sym) ? pk_error(s->ctx) : 0;
    for (i = 0; i < k->n_phrase; i++) {
        if (k->unit[i].n == 0 && pk_make_one(s, i))
            return pk_error(s->ctx);
    }
    return 0;
}

/* `n` byte lengths, and then what they are of: the offsets of each and of the end, or NULL */
static uint32_t *pk_read_groups(BCReaderState *s, uint32_t n)
{
    const uint8_t *start = s->ptr;
    uint32_t i, off, *at = js_malloc(s->ctx, (n + 1) * sizeof(*at));

    if (!at)
        return NULL;
    for (i = 0; i < n; i++) {
        if (bc_get_leb128(s, &at[i]))
            goto fail;
    }
    if (pk_check(s, start, s->ptr))
        goto fail;
    off = s->ptr - s->buf_start;
    for (i = 0; i <= n; i++) {
        uint32_t d = i < n ? at[i] : 0;
        at[i] = off;
        if (d > (size_t)(s->buf_end - s->buf_start) - off) {
            pk_error(s->ctx);
            goto fail;
        }
        off += d;
    }
    s->ptr = s->buf_start + off;
    return at;
 fail:
    js_free(s->ctx, at);
    return NULL;
}

/* Fill `tab`, of 1 << `bits` numbers, for a complete code of `n` symbols, count[l] of them with the length `l`. `val` has the numbers in the order
   of the codes, which are read from their first bit on. The part for the codes of up to `l` bits repeats in the part for one bit more. */
static inline __attribute__((always_inline)) void pk_fill_table(void *tab, int bits, const uint32_t *val, int n, const int *count, bool wide)
{
    const size_t size = wide ? 4 : 2;
    uint32_t code = 0, end = 1;
    int len = 0, left, i;

    if (n > 1) {
        for (len = 1; count[len] == 0; len++)
            continue;
        end = 1u << len;
    }
    left = n > 1 ? count[len] : 1;
    for (i = 0;; i++) {
        uint32_t bit;

        if (wide)
            ((uint32_t *)tab)[code] = val[i];
        else
            ((uint16_t *)tab)[code] = val[i];
        if (code == end - 1)
            break;
        /* the next code: one more, with the bits the other way round */
        bit = 1u << (31 - clz32(code ^ (end - 1)));
        code = (code & (bit - 1)) | bit;
        if (--left == 0) {
            do {
                memcpy((uint8_t *)tab + end * size, tab, end * size);
                end <<= 1;
            } while ((left = count[++len]) == 0);
        }
    }
    for (; len < bits; len++, end <<= 1)
        memcpy((uint8_t *)tab + end * size, tab, end * size);
}

/* Make table `i` from its list. If that is damaged, the table gives the symbol 0 with no bits, and BCPack.bad says so. */
static no_inline void pk_make_table(BCPack *k, int i)
{
    const PkTableList *l = &k->list[i];
    const int n = l->n;
    int sym = -1, bits, shift, count[16] = { 0 }, next[16], c, room, bad = 0, j;
    uint16_t syms[PK_MAX_SYM];
    uint8_t lens[PK_MAX_SYM];
    uint32_t vals[PK_MAX_SYM];
    size_t at;
    PkReader r;

    pk_open(&r, k, k->file + (l->bit >> 3), k->file_end);
    r.bit += l->bit & 7;
    at = r.bit;
    for (j = 0; j < n; j++) {
        uint32_t w, gap;
        int m;

        /* two symbols are up to 50 bits */
        if (!(j & 1))
            pk_fill(&r);
        /* groups of two bits with a third that says whether another follows, seven at the most */
        m = ctz32((~(uint32_t)r.w & 0x24924) | 0x100000) + 1;
        w = pk_raw(&r, m);
        gap = (w & 3) | (w >> 1 & 0xc) | (w >> 2 & 0x30) | (w >> 3 & 0xc0) | (w >> 4 & 0x300) | (w >> 5 & 0xc00) | (w >> 6 & 0x3000);
        bad |= gap == 0 && j > 0;
        sym += gap + (j == 0);
        c = pk_raw(&r, 4);
        syms[j] = sym;
        lens[j] = c;
        count[c]++;
    }
    for (bits = PK_MAX_BITS; bits > 0 && count[bits] == 0; bits--)
        continue;
    for (c = PK_MAX_BITS + 1; c < 16; c++)
        bad |= count[c];
    if (bad || sym >= PK_MAX_SYM || (n > 1 && count[0]) || bits != l->bits || r.bit != at + l->size)
        goto bad;
    /* the lengths have to form a complete code */
    room = 1 << PK_MAX_BITS;
    for (c = n == 1 ? 0 : 1; c <= PK_MAX_BITS; c++)
        room -= count[c] << (PK_MAX_BITS - c);
    if (n == 1 ? lens[0] != 0 : room != 0)
        goto bad;
    /* the symbols in the order of their codes */
    for (c = 0, shift = 0; c <= PK_MAX_BITS; c++) {
        next[c] = shift;
        shift += count[c];
    }
    if (l->first == 0) {
        for (j = 0; j < n; j++)
            vals[next[lens[j]]++] = syms[j] | (uint32_t)lens[j] << PK_SYM_BITS;
        pk_fill_table(k->ph, bits, vals, n, count, true);
        k->ph_mask = (1 << bits) - 1;
        return;
    }
    for (j = 0; j < n; j++) {
        bad |= syms[j] >= PK_ENTRY_ESC && syms[j] != PK_ESC;
        vals[next[lens[j]]++] = (syms[j] == PK_ESC ? PK_ENTRY_ESC : syms[j]) << 4 | lens[j];
    }
    if (bad)
        goto bad;
    pk_fill_table(k->entry + l->first, bits, vals, n, count, false);
    k->tab[i].mask = (1 << bits) - 1;
    k->tab[i].first = l->first;
    return;
bad:
    k->bad = true;
    if (l->first != 0) {
        k->entry[l->first] = 0;
        k->tab[i].mask = 0;
        k->tab[i].first = l->first;
    }
}

/* Give the contexts of the operand classes, which are operands, the classes' tables; `tab` has them from PK_REG on. */
static void pk_operand_contexts(BCPack *k, const uint16_t *tab)
{
    int op, m;

    for (op = 0; op < 256; op++) {
        const PkOp *o = &k->op[op];
        for (m = 0; o->n != 0xff && m < o->n; m++) {
            int cls;
            switch (o->kind[m]) {
            case 'r': cls = PK_REG; break;
            case 'u': cls = PK_SLOT; break;
            case 'b': cls = PK_KIND; break;
            case 'i': cls = PK_IMM8; break;
            case 'I': cls = PK_IMM32; break;
            case 'c': cls = PK_CONST; break;
            case 's': cls = PK_SITE; break;
            default: continue;
            }
            k->ctx1[k->base[cls] + o->slot + m] = tab[cls - PK_REG];
        }
    }
}

/* Read the tables and the place of every group of atoms; s->ptr is behind PK_MARK. */
/* Whether a file whose version and checksum have been read is a packed one. */
static bool js_is_packed(const BCReaderState *s)
{
    uint32_t mark;

    return get_leb128(&mark, s->ptr, s->buf_end) > 0 && mark == PK_MARK;
}

/* `h`: the checksum of the blocks' checksums. When all functions are read now, so are these. */
static int pk_open_file(BCReaderState *s, uint32_t h)
{
    JSContext *ctx = s->ctx;
    const size_t size = s->buf_end - s->buf_start, n = (size + BC_BLOCK_SIZE + 3) / (BC_BLOCK_SIZE + 4);
    BCPack *k;

    if (is_be() || size < 64 + 4 * n)
        return pk_error(ctx);
    s->buf_end -= 4 * n;
    s->file_end = s->buf_end;
    k = js_mallocz(ctx, sizeof(*k));
    if (!k)
        return -1;
    s->pack = k;
    k->file = s->file_start;
    k->file_end = s->file_end;
    if (h == UINT32_MAX)
        return 0;
    if (h != bc_csum(s->buf_end, 4 * n)) {
        JS_ThrowSyntaxError(ctx, "checksum error");
        return -1;
    }
    k->checked = js_mallocz(ctx, (n + 7) / 8);
    if (!k->checked || pk_check(s, k->file, s->defer_atoms ? k->file + 1 : k->file_end))
        return -1;
    return 0;
}

static int pk_read_header(BCReaderState *s)
{
    JSContext *ctx = s->ctx;
    BCPack *k;
    PkReader r;
    uint32_t n_atoms, n_hot, n_text, n_tab, n_shape, n_single, n_phrase, size, key = 0, i, j, n_groups, off;
    int cls, n1, n_entry = 1, phrases = -1;
    const uint8_t *end;
    bool positions;
    uint16_t operand_tab[PK_SITE - PK_REG + 1];
    bool operands = false;        /* their contexts have been set */

    /* the instructions are put together as little-endian numbers */
    if (is_be() || s->buf_end - s->buf_start < 64)
        return pk_error(ctx);
    k = s->pack; /* js_open_packed made it */
    if (bc_get_leb128(s, &n_atoms) || bc_get_leb128(s, &n_hot) || bc_get_leb128(s, &n_text) || bc_get_leb128(s, &n_tab) || bc_get_leb128(s, &n_shape) || bc_get_leb128(s, &n_single) ||
        bc_get_leb128(s, &n_phrase) || bc_get_leb128(s, &size))
        return -1;
    if (size > (size_t)(s->buf_end - s->ptr) || pk_check(s, s->ptr, s->ptr + size))
        return pk_error(ctx);
    positions = n_atoms & 1;
    n_atoms >>= 1;
    if (n_atoms > 1000 * 1000 || n_hot > PK_MAX_HOT || n_text > PK_MAX_TEXT || n_tab == 0 || n_tab > 0xfffe || n_shape > PK_SHAPE_ESC || n_single > PK_MAX_PHRASE || n_phrase > PK_MAX_PHRASE - n_single || size > (size_t)(s->buf_end - s->ptr) ||
        n_tab > size)
        return pk_error(ctx);
    s->idx_to_atom_count = n_atoms;
    k->positions = s->pack_positions = positions;
    end = s->ptr + size;
    n_groups = (n_atoms + PK_GROUP - 1) / PK_GROUP;
    k->tab = js_malloc(ctx, n_tab * sizeof(k->tab[0]));
    k->list = js_malloc(ctx, n_tab * sizeof(k->list[0]));
    k->n_shape = n_shape;
    k->n_single = n_single;
    k->n_phrase = n_single + n_phrase;
    n1 = k->n_phrase + 1;
    k->unit = js_mallocz(ctx, n1 * sizeof(k->unit[0]));
    k->form = js_mallocz(ctx, (n_single + 1) * sizeof(k->form[0]));
    k->part = js_malloc(ctx, (n_phrase + 1) * sizeof(k->part[0]));
    k->offset = js_malloc(ctx, n1 * sizeof(k->offset[0]));
    n1 = pk_ctx_bases(k->base);
    k->shape = js_malloc(ctx, (n_shape + 1) * sizeof(k->shape[0]));
    k->hot = js_malloc(ctx, (n_hot + 1) * sizeof(k->hot[0]));
    k->ctx1 = js_malloc(ctx, n1 * sizeof(k->ctx1[0]));
    if (!k->tab || !k->list || !k->unit || !k->form || !k->part || !k->offset || !k->shape || !k->hot || !k->ctx1)
        return -1;
    for (i = 0; i < n_shape; i++)
        k->shape[i][0] = PK_NO_SHAPE;
    for (i = 0; i < n_phrase; i++)
        k->part[i][0] = PK_NO_PART;
    if (js_resize_array(ctx, (void **)&k->need, sizeof(*k->need), &k->size_need, 1) ||
        js_resize_array(ctx, (void **)&k->piece, sizeof(*k->piece), &k->size_piece, 1))
        return -1;
    k->need[0] = (PkNeed){ 0, -1 };
    memset(&k->piece[0], 0, sizeof(k->piece[0]));
    k->n_need = k->n_piece = 1;
    memset(k->ctx1, 0xff, n1 * sizeof(k->ctx1[0]));
    k->atom_bits = pk_atom_bits(n_atoms);
    k->n_hot = n_hot;
    pk_op_init(k->op);
    for (i = 1; i < 256; i++)
        k->spread[i] = k->spread[i & (i - 1)] | (uint64_t)1 << (8 * ctz32(i));

    for (i = 0, off = 0; i < n_hot; i++) {
        uint32_t d;
        if (bc_get_leb128(s, &d))
            return -1;
        off += d;
        k->hot[i] = off;
    }
    pk_open(&r, k, s->ptr, s->buf_end);
    for (i = 0; i < 256; i++) {
        k->text[i] = i;
        k->text_len[i] = 1;
    }
    for (; i < 256 + n_text; i++) {
        uint32_t a, b;

        pk_fill(&r);
        a = pk_raw(&r, PK_TEXT_BITS);
        b = pk_raw(&r, PK_TEXT_BITS);
        if (a >= i || b >= i || k->text_len[a] + k->text_len[b] > 8)
            return pk_error(ctx);
        k->text[i] = k->text[a] | k->text[b] << (8 * k->text_len[a]);
        k->text_len[i] = k->text_len[a] + k->text_len[b];
    }
    k->n_text = i;
    k->ph[0] = PK_ESC;            /* for a file without the table */
    memset(operand_tab, 0xff, sizeof(operand_tab));
    for (i = 0; i < n_tab; i++) {
        uint32_t d = 0, n = 0, c1;
        int shift, bits, c, level;

        pk_fill(&r);
        for (shift = 0; shift < 35; shift += 7) {
            c = pk_raw(&r, 8);
            d |= (uint32_t)(c & 0x7f) << shift;
            if (!(c & 0x80))
                break;
        }
        pk_fill(&r);
        c = pk_raw(&r, 8);
        n = c & 0x7f;
        if (c & 0x80)
            n |= pk_raw(&r, 8) << 7;
        if (i > 0 && d == 0)
            return pk_error(ctx);
        key += d;
        if (n == 0 || n > PK_MAX_SYM || pk_close(&r) > end)
            return pk_error(ctx);
        /* the size of the list in bits, and the longest code */
        pk_fill(&r);
        size = pk_raw(&r, 7);
        for (shift = 7; pk_raw(&r, 1) && shift < 28; shift += 7)
            size |= pk_raw(&r, 7) << shift;
        bits = size & 15;
        size >>= 4;
        if (bits > PK_MAX_BITS || size > (size_t)(end - r.p) * 8 - r.bit)
            return pk_error(ctx);
        k->list[i] = (PkTableList){ (uint32_t)((r.p - k->file) * 8 + r.bit), size, n_entry, n, bits };
        r.bit += size;
        level = key >> 30;
        cls = PK_KEY_CLASS(key);
        if (cls >= PK_CLASSES || (cls == PK_PH && level != 0))
            return pk_error(ctx);
        k->tab[i] = (PkTable){ 0, 0, i };
        if (cls == PK_PH) {
            k->list[i].first = 0;
            phrases = i;
        } else {
            n_entry += 1 << bits;
        }
        c1 = key & 0xffffff;
        if (level == 0) {
            int z;
            if (c1 != 0)
                return pk_error(ctx);
            if (PK_IS_OPERAND(cls)) {
                operand_tab[cls - PK_REG] = i;
            } else {
                for (z = 0; z < pk_ctx_size[cls]; z++)
                    k->ctx1[k->base[cls] + z] = i;
            }
        } else if (level == 1) {
            if (c1 >= pk_ctx_size[cls])
                return pk_error(ctx);
            if (!operands) {
                pk_operand_contexts(k, operand_tab);
                operands = true;
            }
            /* the classes' own tables came first; a class without one has no symbol outside its contexts */
            c = k->ctx1[k->base[cls] + c1];
            if (c != 0xffff)
                k->tab[i].up = c;
            k->ctx1[k->base[cls] + c1] = i;
        } else {
            return pk_error(ctx);
        }
    }
    if (pk_close(&r) != end)
        return pk_error(ctx);
    k->entry = js_malloc(ctx, n_entry * sizeof(k->entry[0]));
    if (!k->entry)
        return -1;
    k->entry[0] = PK_ENTRY_ESC << 4;
    /* the phrases are always used, and their table is the one without an entry for "not made" */
    if (phrases >= 0)
        pk_make_table(k, phrases);
    if (k->bad)
        return pk_error(ctx);
    s->ptr = end;
    if (!operands)
        pk_operand_contexts(k, operand_tab);
    /* a context no symbol was written in: whatever table it names, its codes are checked like any other's */
    for (i = 0; i < n1; i++) {
        if (k->ctx1[i] == 0xffff)
            k->ctx1[i] = 0;
    }
    if (!(k->dict = pk_read_groups(s, PK_DICT_GROUPS(n_shape, n_single + n_phrase))) || !(k->group = pk_read_groups(s, n_groups)))
        return -1;
    s->idx_to_atom = js_mallocz(ctx, (n_atoms + 1) * sizeof(s->idx_to_atom[0]));
    if (!s->idx_to_atom)
        return -1;
    return 0;
}

/* Intern the group of atoms number `idx` is in: atoms are numbered as code first names them, so the others are about to be used too. */
static int pk_intern_group(BCReaderState *s, uint32_t idx)
{
    JSContext *ctx = s->ctx;
    BCPack *k = s->pack;
    const uint8_t *buf = s->file_start;
    const uint8_t *buf_end = s->file_end;
    uint32_t g = idx / PK_GROUP, i = g * PK_GROUP, n = min_uint32(i + PK_GROUP, s->idx_to_atom_count);
    PkReader r;

    const PkTable *tab = &k->tab[k->ctx1[k->base[PK_CHAR]]];

    if (pk_check(s, buf + k->group[g], buf + k->group[g + 1]))
        return -1;
    pk_open(&r, k, buf + k->group[g], buf_end);
    for (; i < n; i++) {
        JSAtom atom;
        int type, wide;
        int64_t len;
        uint32_t c;
        JSString *p;

        pk_fill(&r);
        type = pk_sym1(&r, PK_ATYPE, 0);
        if (type < 2) {
            atom = pk_raw(&r, 16);
            if (!__JS_AtomIsConst(atom) || atom == JS_ATOM_NULL || k->bad)
                return pk_error(ctx);
        } else {
            wide = type & 1;
            type >>= 1;
            len = pk_get_num(&r, PK_ALEN, 0);
            if (type < JS_ATOM_TYPE_STRING || type >= JS_ATOM_TYPE_PRIVATE || len < 0 || len > JS_STRING_LEN_MAX ||
                len > (int64_t)(buf_end - buf) * 8)
                return pk_error(ctx);
            p = js_alloc_string(ctx, len, wide);
            if (!p)
                return -1;
            if (wide) {
                for (c = 0; c < len; c++) {
                    pk_fill(&r);
                    str16(p)[c] = pk_sym1(&r, PK_CHAR, 0) & 0xff;
                    str16(p)[c] |= pk_raw(&r, 8) << 8;
                }
            } else {
                uint8_t *dst = str8(p);
                size_t filled = r.bit;

                pk_fill(&r);
                for (c = 0; c < len;) {
                    uint64_t text;
                    int piece, size;

                    if (r.bit - filled > 57 - 32) {
                        pk_fill(&r);
                        filled = r.bit;
                    }
                    piece = pk_code(&r, tab);
                    if (piece >= k->n_text)
                        break;
                    text = k->text[piece];
                    size = k->text_len[piece];
                    if (likely(c + 8 <= len)) {
                        put_u64(dst + c, text);
                        c += size;
                    } else {
                        if (size > len - c)
                            break;
                        for (; size > 0; size--, text >>= 8)
                            dst[c++] = text;
                    }
                }
                if (c != len) {
                    js_free_string(ctx->rt, p);
                    return pk_error(ctx);
                }
                str8(p)[len] = '\0';
            }
            if (pk_close(&r) > buf + k->group[g + 1] || k->bad) {
                js_free_string(ctx->rt, p);
                return pk_error(ctx);
            }
            if (s->idx_to_atom[i] != JS_ATOM_NULL) {
                js_free_string(ctx->rt, p);
                continue;
            }
            atom = __JS_NewAtom(ctx->rt, p, type);
            if (atom == JS_ATOM_NULL)
                return s->error_state = -1;
        }
        s->idx_to_atom[i] = atom;
    }
    return 0;
}

/* The atom that follows, with a reference if it is to be `counted`. `next` is the number a new one gets; `recent` holds the last atoms themselves. */
static inline __attribute__((always_inline)) int pk_read_atom(BCReaderState *s, PkReader *r, PkRecent *recent, const PkTable *t, uint32_t *next, bool counted, JSAtom *patom)
{
    const BCPack *k = r->k;
    JSContext *ctx = s->ctx;
    JSAtom atom;
    uint32_t v;
    int sym;

    pk_fill(r);
    sym = pk_code(r, t);
    if ((unsigned)(sym - PK_A_RECENT) < PK_RECENT) {
        unsigned i = sym - PK_A_RECENT;
        if (unlikely(!recent || i >= recent->n))
            goto bad;
        atom = recent->v[(recent->n - 1 - i) % PK_RECENT];
    } else {
        if (sym == PK_A_NEW) {
            v = s->first_atom + (*next)++;
        } else if (sym == PK_A_RAW) {
            v = pk_raw(r, k->atom_bits);
        } else if (sym == PK_A_INT) {
            int64_t n = pk_get_num(r, PK_ATOMINT, 0);
            if (n < 0 || n > JS_ATOM_MAX_INT)
                goto bad;
            *patom = __JS_AtomFromUInt32((uint32_t)n);
            return 0;
        } else if (sym - PK_A_HOT < k->n_hot) {
            v = k->hot[sym - PK_A_HOT];
        } else {
            goto bad;
        }
        atom = v;
        if (v >= s->first_atom) {
            v -= s->first_atom;
            if (unlikely(v >= s->idx_to_atom_count))
                goto bad;
            atom = s->idx_to_atom[v];
            if (unlikely(atom == JS_ATOM_NULL)) {
                if (pk_intern_group(s, v))
                    goto bad;
                atom = s->idx_to_atom[v];
            }
        }
    }
    if (recent)
        pk_recent_add(recent, atom);
    *patom = counted ? JS_DupAtom(ctx, atom) : atom;
    return 0;
 bad:
    *patom = JS_ATOM_NULL;
    return pk_error(ctx);
}

/* A number of a table, of a reader that was filled when it was at bit `filled`: filled again only if what is left may be too short for a code with
   both its escapes. */
static inline __attribute__((always_inline)) int64_t pk_next_num(PkReader *r, const PkTable *t, size_t *filled)
{
    if (r->bit - *filled > 57 - 2 * 15 - PK_SYM_BITS) {
        pk_fill(r);
        *filled = r->bit;
    }
    int sym = pk_code(r, t);
    if (likely(sym < PK_N_BIG))
        return sym + PK_N_MIN;
    int64_t v = pk_number(r, sym);
    pk_fill(r);
    *filled = r->bit;
    return v;
}

static inline const PkTable *pk_tab(const BCPack *k, int cls, int c1)
{
    return &k->tab[k->ctx1[k->base[cls] + c1]];
}

static no_inline int pk_get_atom(BCReaderState *s, PkReader *r, PkRecent *recent, int c1, uint32_t *next, bool counted, JSAtom *patom)
{
    return pk_read_atom(s, r, recent, &r->k->tab[r->k->ctx1[r->k->base[PK_ATOM] + c1]], next, counted, patom);
}

/* A name in the head of a function, `borrow`ed from the atoms of the source or with a reference. */
static no_inline int pk_get_name(BCReaderState *s, PkReader *r, int c1, bool borrow, JSAtom *patom)
{
    return pk_read_atom(s, r, NULL, &r->k->tab[r->k->ctx1[r->k->base[PK_ATOM] + c1]], &s->pack_next, !borrow, patom);
}

/* What reading a function's instructions keeps, apart from the reader and the base. */
typedef struct PkRun {
    BCReaderState *s;
    JSFunctionBytecode *b;
    PkRecent *recent;
    const uint8_t *is_object;
    uint32_t *next_atom;
    uint8_t *code;                /* the instructions, with room for a phrase behind them */
    int *start;                   /* the offset of each */
    int *fix;                     /* branches: twice the operand's offset, plus one if it is a byte; and the instruction they name */
    JSAtom *atoms;                /* the atoms the code has a reference to: what does not decode cannot be searched for them */
    int n_fix, n_atoms, site;
    int64_t next_const;
    uint8_t *line, *line_end;     /* the position table */
    int last_pc;
    bool positions;               /* they are read, from `back` */
    PkReader back;
    int n;                        /* instructions read */
    int pos;                      /* bytes of them */
    int flags;                    /* of all instructions */
    uint64_t bad;                 /* the top bits of its four parts are set by a register out of range */
    uint64_t slots_bad;           /* and by a slot */
    uint64_t have;                /* the function's counts as PkNeed.count, with the top bits set */
    int var_hi;
} PkRun;

static no_inline int pk_grow_lines(PkRun *x)
{
    BCReaderState *s = x->s;
    size_t used = x->line - s->pack_line_buf, size = (x->line_end - s->pack_line_buf) * 2 + 1024;
    uint8_t *p = js_realloc(s->ctx, s->pack_line_buf, size);

    if (!p)
        return -1;
    s->pack_line_buf = p;
    x->line = p + used;
    x->line_end = p + size;
    return 0;
}

/* The position of the instruction at `pos`, as an entry of the position table. */
static inline __attribute__((always_inline)) int pk_read_pos(PkRun *x, const PkTable *t, int pos, bool line)
{
    PkReader *const r = &x->back;
    int64_t dline = 0, dcol;
    int dpc = pos - x->last_pc;
    uint8_t *p;
    uint32_t v;

    if (unlikely(x->line_end - x->line < 24) && pk_grow_lines(x))
        return -1;
    pk_fill_back(r);
    p = x->line;
    if (likely(!line && dpc <= PC2LINE_DIFF_PC_MAX)) {
        int sym = pk_code(r, t);
        *p++ = -PC2LINE_BASE + dpc * PC2LINE_RANGE + PC2LINE_OP_FIRST;
        dcol = pk_number1(r, sym, true);
        v = (uint32_t)dcol << 1 ^ -((uint32_t)dcol >> 31);
        while (unlikely(v > 0x7f)) {
            *p++ = v | 0x80;
            v >>= 7;
        }
        *p++ = v;
        x->line = p;
        x->last_pc = pos;
        return 0;
    }
    if (line) {
        dline = pk_number1(r, pk_sym1(r, PK_LINE, 0), true);
        pk_fill_back(r);
    }
    dcol = pk_number1(r, pk_code(r, t), true);
    if (likely(dline >= PC2LINE_BASE && dline < PC2LINE_BASE + PC2LINE_RANGE && dpc <= PC2LINE_DIFF_PC_MAX)) {
        *p++ = (dline - PC2LINE_BASE) + dpc * PC2LINE_RANGE + PC2LINE_OP_FIRST;
    } else {
        *p++ = 0;
        for (v = dpc; v > 0x7f; v >>= 7)
            *p++ = v | 0x80;
        *p++ = v;
        for (v = (uint32_t)dline << 1 ^ -((uint32_t)dline >> 31); v > 0x7f; v >>= 7)
            *p++ = v | 0x80;
        *p++ = v;
    }
    for (v = (uint32_t)dcol << 1 ^ -((uint32_t)dcol >> 31); v > 0x7f; v >>= 7)
        *p++ = v | 0x80;
    *p++ = v;
    x->line = p;
    x->last_pc = pos;
    return 0;
}

static inline __attribute__((always_inline)) int pk_read_const(PkRun *x, PkReader *r, const PkTable *t, bool closure, uint8_t *dst)
{
    int64_t v = pk_number(r, pk_code(r, t)) + x->next_const;

    if (unlikely(v < 0 || v >= x->b->cpool_count) || (closure && x->is_object[v]))
        return -1;
    if (v >= x->next_const)
        x->next_const = v + 1;
    put_u32(dst, v);
    return 0;
}

/* One instruction, operand by operand. Returns its length, or -1. */
static no_inline int pk_read_instruction(PkRun *x, PkReader *r, uint32_t *pbase, int pos, int n)
{
    const BCPack *k = r->k;
    JSFunctionBytecode *b = x->b;
    JSContext *ctx = x->s->ctx;
    uint8_t *dst = x->code + pos;
    int op, m, at, kind = -1, i;
    int32_t ops[10] = { 0 };
    const PkOp *o;
    int64_t v;
    uint32_t base = *pbase;

    pk_fill(r);
    op = pk_sym1(r, PK_OP, 0);
    if (op > 255 || (o = &k->op[op])->n == 0xff)
        return -1;
    dst[0] = op;
    for (m = 0, at = 1; m < o->n; at += o->size[m++]) {
        int sym;
        uint32_t reg;

        if (o->kind[m] != 'r')
            continue;
        pk_fill(r);
        sym = pk_sym1(r, PK_REG, o->slot + m);
        if (sym > PK_R_OTHER)
            return -1;
        reg = sym < PK_R_NUMBER ? base + sym - PK_R_NEAR : sym < PK_R_OTHER ? sym - PK_R_NUMBER : pk_get_num(r, PK_REGN, 0);
        if (reg >= (uint32_t)(o->narrow ? min_int(REGVM_NARROW_REG_MAX, b->regvm_reg_count) : b->regvm_reg_count))
            return -1;
        if (m == 0)
            *pbase = reg;
        ops[m] = reg * sizeof(JSValue);
        if (o->narrow)
            dst[at] = ops[m];
        else
            put_u16(dst + at, ops[m]);
    }
    for (m = 0, at = 1; m < o->n; at += o->size[m++]) {
        int slot = o->slot + m;

        pk_fill(r);
        switch (o->kind[m]) {
        case 'r':
            break;
        case 'c':
            if (!((op == ROP_load_const || op == ROP_binary_cpool) && kind == REG_CONST_ATOM)) {
                if (pk_read_const(x, r, &k->tab[k->ctx1[k->base[PK_CONST] + slot]], op == ROP_make_closure, dst + at))
                    return -1;
                ops[m] = get_u32(dst + at);
                break;
            }
            /* fall through */
        case 'a': {
            JSAtom atom;
            if (pk_get_atom(x->s, r, x->recent, op, x->next_atom, !x->s->lazy_src, &atom))
                return -1;
            put_u32(dst + at, atom);
            ops[m] = atom;
            x->atoms[x->n_atoms++] = atom;
            break;
        }
        case 'u':
            v = pk_number(r, pk_sym1(r, PK_SLOT, slot));
            if (v < 0 || v > 0xffff)
                return -1;
            put_u16(dst + at, v);
            ops[m] = v;
            break;
        case 's':
            v = pk_number(r, pk_sym1(r, PK_SITE, slot)) + x->site;
            if (v < 0 || v > 0xffff)
                return -1;
            if (v != REG_IC_NONE && v >= x->site)
                x->site = v + 1;
            put_u16(dst + at, v);
            ops[m] = v;
            break;
        case 'b':
            v = pk_number(r, pk_sym1(r, PK_KIND, slot));
            if (v < 0 || v > 0xff)
                return -1;
            kind = ops[m] = dst[at] = v;
            break;
        case 'i':
            v = pk_number(r, pk_sym1(r, PK_IMM8, slot));
            if (v < -128 || v > 127)
                return -1;
            ops[m] = dst[at] = v;
            break;
        case 'I':
            v = pk_number(r, pk_sym1(r, PK_IMM32, slot));
            if (v < INT32_MIN || v > INT32_MAX)
                return -1;
            put_u32(dst + at, v);
            ops[m] = v;
            break;
        case 't':
            v = pk_number(r, pk_sym1(r, PK_BRANCH, op)) + n + 1;
            if (v < 0 || v > INT32_MAX)
                return -1;
            x->fix[x->n_fix++] = (pos + at) * 2 + o->narrow;
            x->fix[x->n_fix++] = v;
            break;
        }
    }
    if (op == ROP_load_const && ops[1] != REG_CONST_CPOOL && ops[1] != REG_CONST_ATOM)
        return -1;
    if (o->check) {
        if (!regvm_slot_operands_ok(b, op, ops))
            return -1;
        x->var_hi = max_int(x->var_hi, regvm_var_slot_hi(op, ops));
    }
    x->flags |= pk_op_flags(o, op, ops);
    if (x->s->pack_positions && !o->unobserved) {
        pk_fill(r);
        i = pk_sym1(r, PK_POS, op);
        if (!pk_pos_ok(i, o->n_pos))
            return -1;
        for (m = 0; i >> (2 * m); m++) {
            int has = i >> (2 * m) & 3;
            if (has && x->positions && pk_read_pos(x, &k->tab[k->ctx1[k->base[PK_COL] + op]], pos + pk_pos_offset(m), has != 1))
                return -1;
        }
    }
    return o->len;
}

/* The instructions, until there are `len` bytes of them. */
static no_inline int pk_read_phrases(PkRun *x, PkReader *pr, int len)
{
    BCReaderState *const s = x->s;
    const BCPack *const k = pr->k;
    PkReader r = *pr;
    uint8_t *dst = x->code, *const end = dst + len;
    int *start = x->start;
    uint32_t base = 0;            /* times the size of a register */
    unsigned all = 0, site = 0;
    uint64_t bad = 0, slots_bad = 0;
    const uint64_t have = x->have;
    const bool positions = x->positions;
    int var_hi = -1;
    const uint64_t limit = (uint64_t)(0x8000 - x->b->regvm_reg_count) * (((uint64_t)1 << 48) + 1);

    while (dst < end) {
        const PkUnit *u;
        const PkPiece *p;
        const PkNeed *need;
        uint8_t *q;
        const uint32_t first = base;
        uint32_t from = base;     /* what the distances of open registers are from */
        int sym;

        pk_fill(&r);
        sym = pk_phrase(&r);
        if (unlikely(sym >= k->n_phrase)) {
            PkReader r1 = r;
            uint32_t base1 = base / sizeof(JSValue);
            int size;

            if (sym != PK_PH_ESC)
                goto fail;
            x->site = site;
            size = pk_read_instruction(x, &r1, &base1, dst - x->code, start - x->start);
            if (size < 0)
                goto fail;
            r = r1;
            base = base1 * sizeof(JSValue);
            site = x->site;
            *start++ = dst - x->code;
            dst += size;
            continue;
        }
        u = &k->unit[sym];
        if (unlikely(u->n == 0) && pk_load_unit(s, sym))
            goto fail;
        put_u64(dst, u->image + base * k->spread[u->near] + site * k->spread[u->site]);
        /* most have one more or none: it is written in any case, there is room and what follows is written later */
        p = &k->piece[u->piece];
        q = dst + u->step;
        put_u64(q, p->image + base * k->spread[p->near] + site * k->spread[p->site]);
        if (unlikely(u->n_piece > 1)) {
            const PkPiece *p_end = p + u->n_piece;
            do {
                q += p->step;
                p++;
                put_u64(q, p->image + base * k->spread[p->near] + site * k->spread[p->site]);
            } while (p + 1 < p_end);
        }
        /* looked at when all are read: a wrong register is no harm before the code runs */
        bad |= base / sizeof(JSValue) * PK_CHECK_BASE + u->check + limit;
        all |= u->flags;
        base = (uint16_t)((u->flags & PK_UF_KEEP ? base : 0) + u->base);
        site += u->n_site;
        need = &k->need[u->need];
        slots_bad |= ~(have - need->count);
        var_hi = max_int(var_hi, need->var_hi);
        start[0] = dst - x->code;
        if (u->n > 1) {
            const uint8_t *offset = k->offset[sym];
            int i = 1, n = u->n;
            do {
                start[i] = dst - x->code + offset[i];
            } while (++i < n);
        }
        if (u->n_open) {
            const PkOpen *o = &k->open[u->open], *o_end = o + u->n_open;
            do {
                const PkTable *t = &k->tab[o->tab];
                uint8_t *at = dst + o->at;
                int64_t v;

                switch (o->kind) {
                case PK_O_ATOM: {
                    JSAtom atom;
                    if (pk_read_atom(s, &r, x->recent, t, x->next_atom, !s->lazy_src, &atom))
                        goto fail_open;
                    put_u32(at, atom);
                    x->atoms[x->n_atoms++] = atom;
                    break;
                }
                case PK_O_CONST:
                case PK_O_CLOSURE:
                    pk_fill(&r);
                    if (pk_read_const(x, &r, t, o->kind == PK_O_CLOSURE, at))
                        goto fail_open;
                    break;
                case PK_O_IMM:
                    pk_fill(&r);
                    v = pk_number(&r, pk_code(&r, t));
                    if (unlikely(v < INT32_MIN || v > INT32_MAX))
                        goto fail_open;
                    put_u32(at, v);
                    break;
                case PK_O_BASE:
                    from = (uint16_t)((o->ins & PK_OR_NUMBER ? 0 : first) + o->tab);
                    break;
                case PK_O_REG:
                case PK_O_REGN: {
                    int c = PK_R_OTHER;
                    pk_fill(&r);
                    if (o->kind == PK_O_REG) {
                        c = pk_code(&r, t);
                        if (c == PK_R_OTHER) {
                            pk_fill(&r);
                            t = &k->tab[k->ctx1[k->base[PK_REGN]]];
                        }
                    }
                    v = c < PK_R_NUMBER ? (int64_t)(from / sizeof(JSValue)) + c - PK_R_NEAR : c < PK_R_OTHER ? c - PK_R_NUMBER : pk_number(&r, pk_code(&r, t));
                    if (unlikely(v < 0 || v >= x->b->regvm_reg_count || (o->ins & PK_OR_NARROW && v >= REGVM_NARROW_REG_MAX)))
                        goto fail_open;
                    v *= sizeof(JSValue);
                    if (o->ins & PK_OR_NARROW)
                        *at = v;
                    else
                        put_u16(at, v);
                    if (o->ins & PK_OR_BASE)
                        base = v;
                    break;
                }
                default: /* PK_O_BRANCH, PK_O_BRANCH8 */
                    pk_fill(&r);
                    v = pk_number(&r, pk_code(&r, t)) + (start - x->start) + o->ins + 1;
                    if (unlikely(v < 0 || v > INT32_MAX))
                        goto fail_open;
                    x->fix[x->n_fix] = (int)(at - x->code) * 2 + (o->kind == PK_O_BRANCH8);
                    x->fix[x->n_fix + 1] = v;
                    x->n_fix += 2;
                    break;
                }
            } while (++o < o_end);
        }
        if (positions && s->positions_only) {
            /* the units of a lazy source have no lists: few of its functions are ever asked */
            const uint16_t self = sym, *part = sym < k->n_single ? &self : k->part[sym - k->n_single];
            int i, j;

            for (i = 0; i < u->n; i++) {
                const PkForm *f = &k->form[part[i]];
                for (j = 0; f->pos >> (2 * j); j++) {
                    int has = f->pos >> (2 * j) & 3;
                    if (has && pk_read_pos(x, &k->tab[k->ctx1[k->base[PK_COL] + f->op]], dst - x->code + k->offset[sym][i] + pk_pos_offset(j), has != 1))
                        goto fail_open;
                }
            }
        } else if (positions && u->n_pos) {
            const PkOpen *o = &k->open[u->open + u->n_open], *o_end = o + u->n_pos;
            do {
                if (pk_read_pos(x, &k->tab[o->tab], dst - x->code + o->at, o->kind == PK_O_LINE))
                    goto fail_open;
            } while (++o < o_end);
        }
        start += u->n;
        dst += u->len;
        continue;
    fail_open:
        dst += u->len; /* complete, but for the atoms from x->n_atoms on */
        goto fail;
    }
    x->n = start - x->start;
    x->pos = dst - x->code;
    x->flags |= all;
    x->bad = bad;
    x->slots_bad |= slots_bad;
    x->var_hi = max_int(x->var_hi, var_hi);
    x->site = site;
    *pr = r;
    return 0;
 fail:
    x->pos = dst - x->code;
    return -1;
}

/* Decode the instructions into b->regvm_code, and their positions into b->pc2line_buf. They are checked as regvm_wire_decode checks them: a
   template once, when the dictionary is read, and then only against the function's counts. */
static int pk_read_code(BCReaderState *s, JSFunctionBytecode *b, PkReader *r, PkRecent *recent, uint32_t *next_atom, const uint8_t *is_object,
                        const uint8_t **pend, int *pvar_hi)
{
    JSContext *ctx = s->ctx;
    PkRun run, *x = &run;
    int len = b->regvm_len, i, rc = -1;
    const uint64_t counts[4] = { b->arg_count, b->var_count, max_uint32(b->var_ref_count, b->closure_var_count), b->regvm_reg_count };

    memset(x, 0, sizeof(*x));
    x->s = s;
    x->b = b;
    x->recent = recent;
    x->is_object = is_object;
    x->next_atom = next_atom;
    x->var_hi = -1;
    x->positions = s->pack_positions && (!s->lazy_src || s->positions_only);
    if (x->positions)
        pk_open_back(&x->back, s->pack, s->file_start, *pend);
    for (i = 0; i < 4; i++)
        x->have |= (uint64_t)(min_uint32(counts[i], 0x7fff) | 0x8000) << (16 * i);
    if (s->pack_len < len) {
        int cap = len + (len >> 1) + 512;
        uint8_t *t;

        js_free(ctx, s->pack_buf);
        js_free(ctx, s->pack_line_buf);
        s->pack_len = 0;
        s->pack_buf = s->pack_line_buf = NULL;
        /* the code with a phrase behind it, the offsets, two words for a branch and one for an atom: they take at least two and five bytes */
        t = js_malloc(ctx, (size_t)cap * (1 + 2 * sizeof(int)) + (size_t)(cap / 4) * sizeof(JSAtom) + PK_PHRASE_LEN * (2 * sizeof(int) + PK_MAX_LEN * (1 + sizeof(JSAtom))) + 64);
        if (!t)
            return -1;
        s->pack_buf = t;
        s->pack_line_buf = js_malloc(ctx, cap);
        if (!s->pack_line_buf)
            return -1;
        s->pack_len = cap;
        s->pack_line_size = cap;
    }
    x->start = (int *)s->pack_buf;
    x->fix = x->start + s->pack_len + PK_PHRASE_LEN;
    x->atoms = (JSAtom *)(x->fix + s->pack_len + PK_PHRASE_LEN);
    x->code = (uint8_t *)(x->atoms + s->pack_len / 4 + PK_PHRASE_LEN * PK_MAX_LEN / 2);
    x->line = s->pack_line_buf;
    x->line_end = x->line + s->pack_line_size;

    if (pk_read_phrases(x, r, len))
        goto bad;
    if (x->pos != len || ((x->bad | x->slots_bad) & PK_TOP_BITS))
        goto bad;
    for (i = 0; i < x->n_fix; i += 2) {
        int at = x->fix[i] >> 1, size = x->fix[i] & 1 ? 1 : 4, to = x->fix[i + 1];

        if (to >= x->n)
            goto bad;
        to = x->start[to] - (at + size);
        if (size == 1) {
            if (to < -128 || to > 127)
                goto bad;
            x->code[at] = to;
        } else {
            put_u32(x->code + at, to);
        }
    }
    /* it has the number of sites no instruction uses */
    if (x->site + b->regvm_pic_count > UINT16_MAX)
        goto bad;
    b->regvm_pic_count += x->site;
    if (x->line != s->pack_line_buf) {
        b->pc2line_len = x->line - s->pack_line_buf;
        b->pc2line_buf = js_malloc(ctx, b->pc2line_len);
        if (!b->pc2line_buf)
            goto bad;
        memcpy(b->pc2line_buf, s->pack_line_buf, b->pc2line_len);
    }
    if (x->positions)
        *pend -= (x->back.bit + 7) >> 3;
    if (s->positions_only) {
        for (i = 0; i < x->n_atoms && !s->lazy_src; i++)
            JS_FreeAtom(ctx, x->atoms[i]);
        rc = 0;
        goto bad;
    }
    memcpy(b->regvm_code, x->code, len);
    if (x->flags & PK_UF_CAPTURE)
        b->args_captured = 1;
    b->argv_safe = !(x->flags & PK_UF_ARGS);
    s->pack_light = !(x->flags & PK_UF_LIGHT_UNSAFE) && !(b->arg_count != 0 && (x->flags & PK_UF_APPLY_ARGS));
#if QJS_REGVM_THREAD
    b->regvm_all_threaded = !(x->flags & PK_UF_COLD);
#endif
    *pvar_hi = x->var_hi;
    rc = 0;
 bad:
    s->pack_line_size = x->line_end - s->pack_line_buf;
    if (rc) {
        pk_error(ctx);
        for (i = 0; i < x->n_atoms && !s->lazy_src; i++)
            JS_FreeAtom(ctx, x->atoms[i]);
    }
    return rc;
}

static JSValue pk_read_function(BCReaderState *s, const JSFunctionBytecode *parent);
static int pk_read_function_body(BCReaderState *s, JSFunctionBytecode *b);

/* The body of `b`, from s->ptr, `body_len` bytes. */
static int pk_read_body(BCReaderState *s, JSFunctionBytecode *b, uint32_t body_len, const uint32_t first_atom)
{
    JSContext *ctx = s->ctx;
    const uint8_t *body = s->ptr, *file_end = s->file_end, *outer_end = s->buf_end, *end;
    uint8_t small[64], *is_object = small;
    PkReader r;
    PkRecent recent;
    int i, k, objects = 0, next_ref = 0, var_hi = -1, rc = -1;
    uint32_t next = first_atom;
    int64_t v;
    bool light;

    if (body_len > (size_t)(file_end - body))
        return pk_error(ctx);
    end = body + body_len;
    if (b->cpool_count > (int)sizeof(small)) {
        is_object = js_malloc(ctx, b->cpool_count);
        if (!is_object)
            return -1;
    }
    recent.n = 0;
    pk_open(&r, s->pack, body, file_end);
    for (i = 0; i < js_vardef_count(b); i++) {
        JSVarDef *vd = &b->vardefs[i];
        int f;

        pk_fill(&r);
        f = pk_sym1(&r, PK_VFLAG, i >= b->arg_count);
        if (f > 0xff)
            goto bad;
        vd->var_kind = f & 15;
        vd->is_const = f >> 4 & 1;
        vd->is_lexical = f >> 5 & 1;
        vd->is_captured = f >> 6 & 1;
        vd->scope_next = -1;
        if ((f & 0x80) && pk_get_atom(s, &r, &recent, PK_A_VAR, &next, !s->lazy_src, &vd->var_name))
            goto done;
        if (vd->is_captured) {
            if (i < b->arg_count)
                b->args_captured = 1;
            v = pk_get_num(&r, PK_VREF, 0) + next_ref;
            if (v < 0 || v >= b->var_ref_count)
                goto bad;
            vd->var_ref_idx = v;
            next_ref = v + 1;
        }
        if (b->pack_scopes) {
            int64_t level = pk_get_num(&r, PK_HEAD, PK_H_SCOPE), link = pk_get_num(&r, PK_HEAD, PK_H_SCOPENEXT);
            if (level < INT32_MIN || level > INT32_MAX || link < ARG_SCOPE_END || link >= (int64_t)js_vardef_count(b))
                goto bad;
            vd->scope_level = level;
            vd->scope_next = link;
        }
    }
    for (i = 0; i < b->cpool_count; i++) {
        pk_fill(&r);
        is_object[i] = pk_sym1(&r, PK_CKIND, 0) != 0;
        objects += is_object[i];
    }
    if (pk_read_code(s, b, &r, &recent, &next, is_object, &end, &var_hi))
        goto done;
    if (s->positions_only) {
        rc = pk_check(s, body, pk_close(&r)) || pk_check(s, end, body + body_len) ? -1 : 0;
        goto done;
    }
    light = s->pack_light;
    b->regvm_owns_atoms = !s->lazy_src;
    if (b->objlit_count > 0) {
        b->objlit_tab = js_mallocz(ctx, sizeof(*b->objlit_tab) * b->objlit_count);
        if (!b->objlit_tab)
            goto done;
    }
    for (i = 0; i < b->objlit_count; i++) {
        JSObjLitTemplate *tpl = &b->objlit_tab[i];

        v = pk_get_num(&r, PK_HEAD, PK_H_PROPS);
        if (v <= 0 || v > JS_OBJLIT_MAX_PROPS)
            goto bad;
        tpl->atoms = js_malloc(ctx, sizeof(JSAtom) * v);
        if (!tpl->atoms)
            goto done;
        for (k = 0; k < v; k++) {
            if (pk_get_atom(s, &r, &recent, PK_A_TEMPLATE, &next, true, &tpl->atoms[k]))
                goto done;
            tpl->prop_count++;
        }
    }
    s->ptr = pk_close(&r);
    if (s->ptr > end)
        goto bad;
    s->buf_end = end;
    for (i = 0; i < b->cpool_count && objects; i++) {
        if (is_object[i]) {
            JSValue val = JS_ReadObjectRec(s);
            if (JS_IsException(val))
                goto done;
            b->cpool[i] = val;
        }
    }
    /* the functions inside check their own */
    if (pk_check(s, body, s->ptr))
        goto done;
    s->pack_next = next;
    s->pack_line = b->line_num;
    s->pack_col = b->col_num;
    s->pack_file = b->filename;
    for (i = 0; i < b->cpool_count; i++) {
        if (!is_object[i]) {
            JSValue val = pk_read_function(s, b);
            if (JS_IsException(val))
                goto done;
            b->cpool[i] = val;
        }
    }
    /* their bodies are behind the last head, so that one of a bundle's many functions costs its head */
    for (i = 0; i < b->cpool_count; i++) {
        if (!is_object[i] && pk_read_function_body(s, JS_VALUE_GET_PTR(b->cpool[i])))
            goto done;
    }
    if (s->pack_positions && s->lazy_src) {
        b->pos_waits = true; /* they are what is left, if anything is */
        b->lazy_off = (uint32_t)(body - s->file_start);
        b->lazy_len = body_len;
        b->lazy_atom = first_atom;
    } else {
        if (s->ptr != end)
            goto bad;
        s->ptr = body + body_len;
    }
    {
        /* as in regvm_wire_decode: the recorded area plus one, 0 if not recorded */
        const int recorded = b->regvm_var_count, need = regvm_blob_var_count(b, var_hi, recorded == 0);

        if (recorded == 0)
            b->regvm_var_count = need;
        else if (recorded - 1 < need || recorded - 1 > b->var_count)
            goto bad;
        else
            b->regvm_var_count = recorded - 1;
    }
    s->pack_light = light; /* the functions inside were read after the code of this one */
    rc = 0;
    goto done;
 bad:
    pk_error(ctx);
 done:
    s->buf_end = outer_end;
    if (is_object != small)
        js_free(ctx, is_object);
    return rc;
}

/* The head of a function, at s->ptr. The body comes later: pk_read_function_body. */
static JSValue pk_read_function(BCReaderState *s, const JSFunctionBytecode *parent)
{
    JSContext *ctx = s->ctx;
    JSFunctionBytecode *b;
    JSFunctionLayout layout;
    JSValue obj = JS_UNDEFINED;
    PkReader r;
    int flags, idx = 0, i, shift;
    bool debug;
    int64_t v[PK_H_LEN + 1], sub;
    uint32_t body_len = 0;
    size_t room = s->file_end - s->file_start, filled;
    const BCPack *const k = s->pack;
    const PkTable *const flag_tab = pk_tab(k, PK_CFLAG, 0);
    bool module_body = s->module_body;
    const bool borrow = s->lazy_src != NULL; /* the names stay the source's: names_borrowed */

    s->module_body = false; /* not the functions in it */
    if (js_check_stack_overflow(ctx->rt, 0)) {
        JS_ThrowStackOverflow(ctx);
        return JS_EXCEPTION;
    }
    pk_open(&r, s->pack, s->ptr, s->file_end);
    i = pk_sym1(&r, PK_SHAPE, 0);
    if (i < s->pack->n_shape) {
        const uint16_t *shape = s->pack->shape[i];
        if (shape[0] == PK_NO_SHAPE && pk_load_shapes(s, i / PK_SHAPES))
            goto fail;
        for (i = 0; i < PK_SHAPE_N; i++)
            v[i] = shape[i];
    } else if (i == PK_SHAPE_ESC) {
        for (i = 0; i < PK_SHAPE_N; i++)
            v[i] = pk_get_num(&r, PK_HEAD, i);
    } else {
        goto bad;
    }
    pk_fill(&r);
    filled = r.bit;
    v[PK_H_CLOSURES] = pk_next_num(&r, pk_tab(k, PK_HEAD, PK_H_CLOSURES), &filled);
    v[PK_H_REGS] = pk_next_num(&r, pk_tab(k, PK_HEAD, PK_H_REGS), &filled);
    v[PK_H_LEN] = pk_next_num(&r, pk_tab(k, PK_HEAD, PK_H_LEN), &filled);
    for (i = 0; i <= PK_H_LEN; i++) {
        if (v[i] < 0)
            goto bad;
    }
    /* the sizes are bounded by the file: no instruction decodes to more than its codes allow, and one takes at least an operand's bits */
    if (v[PK_H_ARGS] > UINT16_MAX || v[PK_H_VARS] > UINT16_MAX || v[PK_H_DEFARGS] > v[PK_H_ARGS] || v[PK_H_VREFS] > UINT16_MAX ||
        v[PK_H_CLOSURES] > UINT16_MAX || v[PK_H_CPOOL] > (int64_t)room || v[PK_H_FLAGS] >> (PK_FLAG_BITS + 2) || v[PK_H_VARAREA] > v[PK_H_VARS] + 1 ||
        v[PK_H_SITES] > UINT16_MAX || v[PK_H_TEMPLATES] > UINT16_MAX || v[PK_H_OBJATOMS] > s->idx_to_atom_count || v[PK_H_REGS] == 0 ||
        v[PK_H_REGS] > REGVM_FRAME_REG_MAX || v[PK_H_CTL] > UINT16_MAX || v[PK_H_LEN] == 0 || v[PK_H_LEN] > (int64_t)room * 64 ||
        v[PK_H_LEN] > INT32_MAX / 16 || (v[PK_H_VARAREA] > 0 && v[PK_H_VARS] > 126))
        goto bad;
    if (js_function_layout((size_t)v[PK_H_CPOOL], (size_t)(v[PK_H_ARGS] + v[PK_H_VARS]), v[PK_H_CLOSURES], 0, (size_t)v[PK_H_LEN], &layout))
        goto bad;
    /* what a body needs is allocated when it is read: js_alloc_body */
    if (s->lazy_src)
        js_function_layout(0, 0, v[PK_H_CLOSURES], 0, 0, &layout);
    b = js_gc_mallocz(ctx, layout.total_size);
    if (!b)
        goto fail;
    JS_REF_COUNT(b) = 1;
    b->names_borrowed = borrow;
    flags = v[PK_H_FLAGS];
    b->has_prototype = bc_get_flags(flags, &idx, 1);
    b->has_simple_parameter_list = bc_get_flags(flags, &idx, 1);
    b->is_derived_class_constructor = bc_get_flags(flags, &idx, 1);
    b->need_home_object = bc_get_flags(flags, &idx, 1);
    b->func_kind = bc_get_flags(flags, &idx, 2);
    b->new_target_allowed = bc_get_flags(flags, &idx, 1);
    b->super_call_allowed = bc_get_flags(flags, &idx, 1);
    b->super_allowed = bc_get_flags(flags, &idx, 1);
    b->arguments_allowed = bc_get_flags(flags, &idx, 1);
    b->backtrace_barrier = bc_get_flags(flags, &idx, 1);
    debug = bc_get_flags(flags, &idx, 1);
    flags >>= PK_FLAG_BITS;
    b->is_strict_mode = (flags & PK_F_STRICT) != 0;
    b->pack_scopes = (flags & PK_F_SCOPES) != 0;
    b->arg_count = v[PK_H_ARGS];
    b->var_count = v[PK_H_VARS];
    b->defined_arg_count = v[PK_H_ARGS] - v[PK_H_DEFARGS];
    b->var_ref_count = v[PK_H_VREFS];
    b->closure_var_count = v[PK_H_CLOSURES];
    b->cpool_count = v[PK_H_CPOOL];
    b->objlit_count = v[PK_H_TEMPLATES];
    b->regvm_pic_count = v[PK_H_SITES];
    if (v[PK_H_VARAREA] > 0)
        b->regvm_var_count = v[PK_H_VARS] - v[PK_H_VARAREA] + 2;
    b->regvm_reg_count = v[PK_H_REGS];
    b->regvm_ctl_count = v[PK_H_CTL];
    b->regvm_len = v[PK_H_LEN];
    b->regvm_compiled = 1;
    if (js_vardef_count(b) != 0 && !s->lazy_src)
        b->vardefs = (void *)((uint8_t *)b + layout.vardefs_offset);
    if (b->closure_var_count != 0)
        b->closure_var = (void *)((uint8_t *)b + layout.closure_var_offset);
    if (b->cpool_count != 0 && !s->lazy_src) {
        b->cpool = (void *)((uint8_t *)b + layout.cpool_offset);
        for (i = 0; i < b->cpool_count; i++)
            b->cpool[i] = JS_UNDEFINED;
    }
    if (!s->lazy_src)
        b->regvm_code = (void *)((uint8_t *)b + layout.byte_code_offset);
    add_gc_object(ctx->rt, GC_HDR(b), JS_GC_OBJ_TYPE_FUNCTION_BYTECODE);
    obj = JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, b);
    if (pk_get_name(s, &r, PK_A_FUNC, borrow, &b->func_name))
        goto fail;
    if (debug) {
        if (v[PK_H_FILE]) {
            if (pk_get_name(s, &r, PK_A_FILE, borrow, &b->filename))
                goto fail;
        } else {
            b->filename = borrow ? s->pack_file : JS_DupAtom(ctx, s->pack_file);
        }
        s->pack_line += pk_get_num(&r, PK_HEAD, PK_H_LINE);
        s->pack_col += pk_get_num(&r, PK_HEAD, PK_H_COL);
        b->line_num = s->pack_line;
        b->col_num = s->pack_col;
    }
    s->pack_file = b->filename;

    pk_fill(&r);
    filled = r.bit;
    for (i = 0; i < b->closure_var_count; i++) {
        JSClosureVar *cv = &b->closure_var[i];
        int64_t at;
        int f;

        if (r.bit - filled > 57 - 2 * 15 - PK_SYM_BITS) {
            pk_fill(&r);
            filled = r.bit;
        }
        f = pk_code(&r, flag_tab);
        cv->closure_type = f & 7;
        cv->is_const = f >> 3 & 1;
        cv->is_lexical = f >> 4 & 1;
        cv->var_kind = f >> 5 & 15;
        if (!bc_closure_type_ok(f & 7, module_body))
            goto bad;
        at = pk_next_num(&r, &k->tab[k->ctx1[k->base[PK_CIDX] + (f & 7)]], &filled);
        if (at < 0 || at > UINT16_MAX)
            goto bad;
        cv->var_idx = at;
        if (f >> 9 & 1) {
            if (pk_get_name(s, &r, PK_A_CLOSURE, borrow, &cv->var_name))
                goto fail;
            pk_fill(&r);
            filled = r.bit;
        } else if (likely((f & 7) == JS_CLOSURE_LOCAL && parent && parent->vardefs && at < parent->var_count)) {
            cv->var_name = parent->vardefs[parent->arg_count + at].var_name;
            if (!borrow)
                JS_DupAtom(ctx, cv->var_name);
        } else {
            cv->var_name = pk_origin_name(parent, f & 7, at);
            if (!borrow)
                JS_DupAtom(ctx, cv->var_name);
        }
    }
    sub = pk_get_num(&r, PK_HEAD, PK_H_SUBATOMS);
    if (sub < 0 || sub > s->idx_to_atom_count)
        goto bad;
    for (shift = 0; shift < 35; shift += 7) {
        int c;
        pk_fill(&r);
        c = pk_raw(&r, 8);
        body_len |= (uint32_t)(c & 0x7f) << shift;
        if (!(c & 0x80))
            break;
    }
    if (pk_close(&r) > s->buf_end || pk_check(s, s->ptr, pk_close(&r)))
        goto bad;
    s->ptr = pk_close(&r);
    if (debug != s->pack_positions)
        goto bad;
    b->lazy_atom = s->pack_next + v[PK_H_OBJATOMS];
    b->lazy_has_debug = debug;
    b->lazy_len = body_len;
    if (s->lazy_src) {
        b->is_lazy = true;
        b->lazy_src = js_lazy_source_dup(s->lazy_src);
        js_fnbc_gc_update(ctx->rt, b);
    } else {
        b->pos_waits = true;    /* until pk_read_function_body */
    }
    s->pack_next += sub;
    b->realm = JS_DupContext(ctx);
    return obj;
 bad:
    pk_error(ctx);
 fail:
    JS_FreeValue(ctx, obj);
    return JS_EXCEPTION;
}

/* The body of a function whose head has been read is at s->ptr. */
static int pk_read_function_body(BCReaderState *s, JSFunctionBytecode *b)
{
    JSContext *ctx = s->ctx;
    const uint32_t len = b->lazy_len, first_atom = b->lazy_atom;

    if (len > (size_t)(s->buf_end - s->ptr))
        return pk_error(ctx);
    if (b->is_lazy) {
        b->lazy_off = (uint32_t)(s->ptr - s->file_start);
        s->ptr += len;
        return 0;
    }
    b->pos_waits = false;
    b->pc2line_buf = NULL;
    b->pc2line_len = 0;
    if (pk_read_body(s, b, len, first_atom))
        return -1;
#if QJS_REGVM_RECORD
#if QJS_AOT
    b->regvm_all_threaded = regvm_code_all_threaded(ctx->rt->regvm_rop_info, b->regvm_code, b->regvm_len);
#endif
    regvm_set_call_desc_read(ctx->rt->regvm_rop_info, b, s->pack_light);
#endif
    js_fnbc_gc_update(ctx->rt, b);
    return 0;
}

static JSValue pk_read_root(BCReaderState *s)
{
    JSValue obj;

    if (bc_get_leb128(s, &s->pack_next))
        return JS_EXCEPTION;
    s->pack_line = s->pack_col = 0;
    s->pack_file = JS_ATOM_NULL;
    obj = pk_read_function(s, NULL);
    if (!JS_IsException(obj) && pk_read_function_body(s, JS_VALUE_GET_PTR(obj))) {
        JS_FreeValue(s->ctx, obj);
        obj = JS_EXCEPTION;
    }
    return obj;
}

/* Reads the source positions of a function whose body is read already. If that fails, no error is left behind: the next one who asks tries again. */
static int js_read_positions(JSContext *ctx, JSFunctionBytecode *b)
{
    JSRuntime *rt = ctx->rt;
    BCReaderState ss, *s = &ss;
    JSLazySource *src = b->lazy_src;
    const uint32_t off = b->lazy_off, len = b->lazy_len, first_atom = b->lazy_atom;
    JSFunctionBytecode copy = *b;
    JSValue pending;
    int i, ret = -1;

    b->pos_waits = false; /* an error thrown here makes a stack trace, too */
    b->pc2line_buf = NULL;
    b->pc2line_len = 0;
    copy.pos_waits = false;
    pending = rt->current_exception;
    rt->current_exception = JS_UNINITIALIZED;
    copy.pc2line_buf = NULL;
    copy.pc2line_len = 0;
    copy.regvm_pic_count = 0;
    copy.vardefs = js_mallocz(ctx, sizeof(copy.vardefs[0]) * max_int(js_vardef_count(b), 1));
    if (copy.vardefs) {
        memset(s, 0, sizeof(*s));
        s->ctx = ctx;
        s->buf_start = s->file_start = src->buf;
        s->buf_end = s->file_end = src->buf + src->buf_len;
        s->ptr = src->buf + off;
        s->first_atom = src->first_atom;
        s->allow_bytecode = true;
        s->idx_to_atom = src->idx_to_atom;
        s->idx_to_atom_count = src->idx_to_atom_count;
        s->atom_offset = src->atom_offset;
        s->lazy_src = src;
        s->pack = src->pack;
        s->pack_positions = s->positions_only = true;
        ret = pk_read_body(s, &copy, len, first_atom);
        s->idx_to_atom = NULL;
        s->atom_offset = NULL;
        s->pack = NULL;
        bc_reader_free(s);
        js_free(ctx, copy.vardefs); /* their names are the source's */
    }
    JS_FreeValue(ctx, rt->current_exception);
    rt->current_exception = pending;
    if (ret) {
        js_free(ctx, js_lines(&copy));
        b->pos_waits = true;
        b->lazy_off = off;
        b->lazy_len = len;
        b->lazy_atom = first_atom;
        return -1;
    }
    b->pc2line_buf = copy.pc2line_buf;
    b->pc2line_len = copy.pc2line_len;
    js_lazy_source_read(rt, src);
    return 0;
}
