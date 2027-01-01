/*
 * Code compiled ahead of time.
 *
 * At the end of a run that is to leave code behind (QJS_JIT_KEEP), every function that proved hot is compiled once more, from all that the run
 * showed of it, as code for another process: every address, those of helpers as well, comes from a table (JJInput.link), and nothing is ever
 * written into the code. Beside the code the file says how such an address is found in a process that runs the same program: the only function
 * object made of that bytecode, what that variable captured, the prototype of this, the shape with these properties. That is an `entity`.
 *
 * It also says what the code takes for granted: that a method is still the one built in, that a bytecode is the same, that a prototype has no
 * such property. These are the `facts`. Code relies on nothing else, and that is so by construction: a first compile marks what the builder looked
 * at, everything in the input that is unmarked, or cannot be named, is taken out, and the code kept is what the compiler makes of the rest.
 *
 * A run that uses the file (QJS_JIT_KEPT) gives the functions of the program their numbers as they appear: a script by a hash of its head, a function
 * inside another by its place among the constants. When a function with code is called, its facts are checked and watched and its table is
 * filled. What is not there yet may be later, so a call further on tries again. If a fact ceases to hold the code is dropped, as any other is.
 *
 * The code is mapped as it is, not writable, and the memory for the tables follows it at the distance the code was linked for. The file belongs
 * to one build of the engine: helpers and offsets are numbers in it. Whoever can write it can run code in the process: it has to be as safe as
 * the program.
 */
#if defined(_WIN32)
#include "quickjs-jit-win.h"
#define open(...)   jwin_open(__VA_ARGS__, 0)
#define pread       jwin_pread
#define pwrite      jwin_pwrite
#define ftruncate   _chsize_s
#define IM_RENAME   jwin_rename
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#define IM_RENAME   rename
#endif
#include "quickjs-jit-rx.h"

#define IM_MAGIC "QJSAOTI2"           /* jit/unit.mjs asks for the same */
#define IM_PAGE ((size_t)16384)     /* no page of the systems this runs on is larger; where one is, code is copied */

/* What an entity is. `a` is another one unless it says otherwise, `x` the tag a value must have. */
enum {
    IE_NONE,
    IE_LAY,                         /* number `a` of the engine's own addresses, see im_lay */
    IE_FN,                          /* bytecode of the program: node `a` */
    IE_SELFFN, IE_SELF,             /* the engine's JS version of builtin `a`: bytecode, function */
    IE_ONLY,                        /* the only function object made of bytecode a */
    IE_GOBJ, IE_GVOBJ, IE_FPROTO,   /* the global object, that of `let` and `const`, Function.prototype */
    IE_CPROTO,                      /* the prototype of class number `a` */
    IE_CELL, IE_CELLV,              /* the home of variable `b` that function a captured; its value */
    IE_PROP, IE_GETTER, IE_SETTER,  /* the value, the getter or the setter of property `b` of a */
    IE_ELEM, IE_PROTO, IE_HOME,     /* element `b`, the prototype, the home object of a */
    IE_POOL,                        /* constant `b` of bytecode a */
    IE_ATOMV,                       /* the string of atom `b` */
    IE_SH0, IE_SHADD,               /* the empty shape with prototype a (0: none), class b and above it the room; shape a and one more property: atom `b`, flags `x`,
                                       bit 7: its objects have outgrown their block */
    IE_SHOF,                        /* the shape of a, a function or a prototype, if it is like shape b; x 1: else shape b itself */
    IE_GSLOT,                       /* where the global `b` has its value */
    IE_CFN, IE_YSITE,               /* where native function a keeps its address; the nursery's number for shape a; x 1: where it keeps what goes with that */
    IE_HOST,                        /* where host function a keeps something, see im_host: x says what and for which entry, b which types that has */
};
/* size: of a shape, the fields its objects have room for; 0: any. */
typedef struct JSImEnt { uint8_t op, x; uint16_t size; uint32_t a, b; } JSImEnt;

/* What has to hold, about entities a, b, c. */
enum {
    IF_CODE,                        /* bytecode a, a function of the program, is what it was */
    IF_BCOF,                        /* the bytecode of function a is b */
    IF_VALUE,                       /* property b (an atom) of a has the value c, and it is reported when that ends */
    IF_LINK,                        /* a has no property b, and its prototype is c; the same */
    IF_GETTER, IF_SETTER,           /* the getter, the setter of property b of a is c; the same */
    IF_NATIVE,                      /* the builtin a is the one the number b says */
    IF_INST,                        /* instances of the constructor a start with shape b */
    IF_MAKES, IF_DIRECT,            /* see jit_makes, jit_direct */
    IF_TRANS,                       /* storing property b in an object of shape a adds it and gives shape c */
    IF_ARRSH, IF_RESH, IF_ITSH,     /* a is the shape of new arrays, of new regexps, of { value, done } */
    IF_TALEN,                       /* a is the shape of typed arrays of the class b, whose length is the engine's; it is reported when that ends */
    IF_GWRITE,                      /* the global a may be written in place */
    IF_COUNT
};

/* How an atom is written: its number in the file's list, or its own when it is the same in every process. */
enum { IA_STR, IA_FIXED, IA_INT, IA_SYM };

/* A function of the program, or one around such a function. Those inside another are behind one another, in the order of their constants. */
typedef struct JSImNode { uint32_t key, first, n, piece, npiece, sig; } JSImNode;      /* key: im_head, or which constant; sig: number + 1 */
typedef struct JSImSig { uint64_t d[2]; uint32_t flags, nargs; } JSImSig;
typedef struct JSImPiece {
    uint64_t sum;                   /* of the code and the record */
    uint32_t node, pc, framed, flags;
    uint32_t code_at, code_len, frame_size, tab_at, ntab, rec_at, rec_len, raw_len, exits_at;
    int32_t save_at;     /* raw_len: of the record when it is unpacked */
} JSImPiece;
#define IM_PUT_EPOCH 1              /* flags: the code relies on what stores do to shapes, */
#define IM_ITER 2                   /* on the engine's array iterator, */
#define IM_TA_PUT 4                 /* on there being no buffer that cannot be written */

/* A regexp's matcher, for subjects of one kind. Its record, packed: what each entry of its table is, a helper or IM_RX_DATA; where each label is in the
   code; its data behind the addresses of the labels, with the program it was made from. */
typedef struct JSImRx {
    uint64_t sum, hash, head;       /* head: the first bytes of the pattern's bytecode, which hold its flags and counts */
    uint32_t bc_len, wide, code_at, code_len, tab_at, ntab, rec_at, rec_len, raw_len, nlabels, prog_at, prog_len;
} JSImRx;
#define IM_RX_DATA 0xffffffffu

typedef struct JSImHead {
    char magic[8];
    uint64_t build, sum;            /* sum: of the file between this head and the code, but for the records, which have their own */
    uint64_t code_off, ncode, ntab; /* all of whole IM_PAGEs */
    uint32_t nroot, nnode, nsig, npiece, nent, natom, nblob, nrec, nrx, pad;
    JJLayout lay;                   /* the numbers the code was made with; no addresses */
} JSImHead;

/* The file's parts are behind one another in this order: matchers, nodes, the first nroot of which are scripts, signatures, pieces, entities, offsets of the
   atoms' strings, the strings, the records. */
/* An assumption of the code that failed: where (a function by its digest and an instruction in it), the reason, and how often. */
typedef struct JSImLesson { uint64_t fn; uint32_t pc, reason, count; } JSImLesson;
#define IM_UNUSED 100               /* as a reason: code from its start, or from `pc`, was never entered; 1 more: that with a frame */
#define IM_WANTED 102               /* it ran in the interpreter, and often */
#define IM_LESSONS 4096             /* a power of two */

extern const JSJITUnit qjs_jit_unit __attribute__((weak));

typedef struct JSJitImage {
    uint8_t *file;
    size_t nfile;
    uint8_t *code;
    uint64_t *tab;                  /* behind the code, or the unit's */
    const JSJITUnit *unit;          /* it is part of the program, see JSJITUnit */
    uint8_t exec;                   /* it can run where it is */
    uint8_t only;                   /* there is no compiler: what has no code here is left to the interpreter */
    uint8_t ready;                  /* im_ready: 1 it can be used, 2 not */
    uint8_t bad;                    /* what was asked for last is not there */
    const JSImHead *h;
    const JSImNode *node;
    const JSImRx *rx;
    void **rx_data;                 /* what the matchers' tables name */
    const JSImSig *sig;
    const JSImPiece *piece;
    const JSImEnt *ent;
    const uint32_t *atom_at;
    const uint8_t *blob, *rec;
    JSAtom *atom;                   /* held */
    JSFunctionBytecode **fn;        /* by node; not counted */
    uint8_t *ok, *whole;            /* by node: its code was compared, 1 the same, 2 not; by piece: its sum was */
    uint16_t *calls;                /* by node, until its code is in place */
    uint32_t *at;                   /* by node: the last loop im_here was told of */
    uint8_t *was;                   /* by node: a function was found for it */
    struct JSImLesson *les;         /* what the code took for granted and was not so; a table by hash, for the next build */
    const char *les_out;
    uint8_t *raw;                   /* the record of piece number raw_no - 1, unpacked */
    uint32_t raw_no, craw;
    uint8_t *used;                  /* by piece: how often it was put in place */
    uint64_t *val;                  /* of the entities, in the attempt `seen` says */
    uint32_t *seen, stamp;
    uint8_t *late;                  /* by entity: it belongs to a function no object was made of yet. Nothing the code meets can be it, so where
                                       the code asks for it, it gets something that is never met (im_nobody) */
    uint8_t anylate;                /* this attempt had such */
    JSObject *nobody;
    JSShape *noshape;
    JSRuntime *rt;
    JSContext *ctx;
    JSJitJob *job;
    uint32_t ninst, ninplace, nmiss, nbroken;
    uint32_t why[IF_COUNT + 32];
} JSJitImage;

typedef struct JSJitBuf { uint8_t *p; size_t n, c; } JSJitBuf;

#define IM_WIDE ((uint64_t)1 << 32)  /* as a number: the value itself follows */
#define IM_TRIES 4096               /* calls after which a function without its code goes without for good */
#define IM_TIMES 6                  /* times code is put in place again after it was dropped */

/* ---- numbers ---- */

static int im_put(JSJitBuf *b, const void *p, size_t n)
{
    if (b->n + n > b->c) {
        size_t c = (b->n + n) * 2 + 4096;
        uint8_t *q = realloc(b->p, c);

        if (q == NULL)
            return 0;
        b->p = q;
        b->c = c;
    }
    if (n != 0)
        memcpy(b->p + b->n, p, n);
    b->n += n;
    return 1;
}

static int im_u(JSJitBuf *b, uint64_t v)
{
    uint8_t t[10];
    int n = 0;

    for (; v >= 0x80; v >>= 7)
        t[n++] = (uint8_t)(v | 0x80);
    t[n++] = (uint8_t)v;
    return im_put(b, t, (size_t)n);
}

typedef struct JSImIn { const uint8_t *p, *end; int bad; } JSImIn;

static uint64_t im_ru(JSImIn *r)
{
    uint64_t v = 0;
    int s = 0;

    for (;;) {
        if (r->p == r->end || s > 63) {
            r->bad = 1;
            return 0;
        }
        v |= (uint64_t)(*r->p & 0x7f) << s;
        if (!(*r->p++ & 0x80))
            return v;
        s += 7;
    }
}

/* The tables that say how the state of the interpreter is made when code is left, for a file: field by field, each value as its distance from what the ones
   before it make likely, so that most are 0 and packing (im_lz) leaves little of them. One description of the form serves both directions. */
typedef struct JSImCols {
    JSJitBuf *b;                    /* written to here, or */
    JSImIn *r;                      /* read from here */
    JJArena *a;
    int ok;
} JSImCols;

/* One value, whose likely one is `guess`. */
static uint32_t im_col(JSImCols *c, uint32_t v, uint32_t guess)
{
    if (c->b != NULL) {
        uint32_t d = v - guess;

        c->ok = c->ok && im_u(c->b, d << 1 ^ (uint32_t)((int32_t)d >> 31));
        return v;
    }
    v = (uint32_t)im_ru(c->r);
    return guess + (v >> 1 ^ (0u - (v & 1)));
}

/* The place of a value (JLOC), whose kind is in the high bits: 0 where it is the likely one. */
static uint32_t im_col_loc(JSImCols *c, uint32_t v, uint32_t guess)
{
    if (c->b != NULL) {
        c->ok = c->ok && im_u(c->b, v == guess ? 0 : (uint64_t)(v << 8 | v >> 24) + 1);
        return v;
    }
    {
        uint64_t q = im_ru(c->r);

        v = (uint32_t)(q - 1);
        return q == 0 ? guess : v >> 8 | v << 24;
    }
}

/* The number of records of a table, and room for them. Each takes a byte or more. */
static void *im_col_table(JSImCols *c, void *p, uint32_t *pn, size_t size)
{
    uint64_t n;

    if (c->b != NULL) {
        c->ok = c->ok && im_u(c->b, *pn);
        return p;
    }
    n = im_ru(c->r);
    p = c->r->bad || n > (uint64_t)(c->r->end - c->r->p) ? NULL : jj_alloc_raw(c->a, (size_t)n * size + 8);
    c->ok = c->ok && p != NULL;
    *pn = p == NULL ? 0 : (uint32_t)n;
    return p;
}

#define IM_LOCS 2048
#define IM_COL(tab, n, field, guess) for (i = 0; i < (n); i++) (tab)[i].field = im_col(&c, (tab)[i].field, guess)

/* Write the tables of `o` to `b`, or read them from `r`. */
static int im_sides(JSJitBuf *b, JSImIn *r, JJArena *a, JJOutput *o)
{
    JSImCols c = { b, r, a, 1 };
    uint32_t last[JJ_MAX_FNS][8] = { { 0 } }, i, j, k, at, *fn_of, *locs;
    uint8_t *seen;
    JSJitSnap *s;

    o->snaps = s = im_col_table(&c, o->snaps, &o->nsnaps, sizeof(*s));
    o->exits = im_col_table(&c, o->exits, &o->nexits, sizeof(o->exits[0]));
    o->sites = im_col_table(&c, o->sites, &o->nsites, sizeof(o->sites[0]));
    o->maps = im_col_table(&c, o->maps, &o->nmaps, 4);
    o->vobjs = im_col_table(&c, o->vobjs, &o->nvobjs, sizeof(o->vobjs[0]));
    o->lrelocs = im_col_table(&c, o->lrelocs, &o->nlrelocs, sizeof(o->lrelocs[0]));
    o->shared = im_col_table(&c, o->shared, &o->nshared, sizeof(o->shared[0]));
    {
        uint64_t n = b != NULL ? o->nwords : im_ru(r);      /* they are at least half as many bytes */

        if (b != NULL)
            c.ok = c.ok && im_u(b, n);
        else if (r->bad || n > 2 * (uint64_t)(r->end - r->p) || (o->words = jj_alloc_raw(a, (size_t)n * 4 + 8)) == NULL)
            n = 0, c.ok = 0;
        o->nwords = (uint32_t)n;
    }
    fn_of = calloc((size_t)o->nsnaps + 1, 4);
    locs = calloc(IM_LOCS, 4);
    seen = calloc((size_t)o->nwords + 1, 1);
    if (!c.ok || fn_of == NULL || locs == NULL || seen == NULL) {
        c.ok = 0;
        goto done;
    }
    /* Snapshots. A place where a function is inlined says which one it is. */
    for (i = 0; i < o->nsnaps && c.ok; i++) {
        uint32_t d = i != 0 ? s[i - 1].parent : JN_NONE, q;

        /* 0: the one before has it too */
        q = im_col(&c, s[i].parent == d ? 0 : i - s[i].parent, 0);
        if (b == NULL)
            s[i].parent = q == 0 ? d : i - q;
        c.ok = c.ok && (s[i].parent == JN_NONE || s[i].parent < i);
    }
    for (i = 0; i < o->nsnaps && c.ok; i++) {
        k = s[i].parent + 1;
        s[i].fn = fn_of[k] = im_col(&c, s[i].fn, fn_of[k]);
        c.ok = c.ok && s[i].fn < JJ_MAX_FNS;
    }
    if (!c.ok)
        goto done;
#define PER_FN(k, field) for (i = 0; i < o->nsnaps; i++) s[i].field = last[s[i].fn][k] = im_col(&c, s[i].field, last[s[i].fn][k])
    PER_FN(0, pc);
    IM_COL(s, o->nsnaps, cur_pc, s[i].pc);
    PER_FN(1, n);
    IM_COL(s, o->nsnaps, first, i != 0 ? s[i - 1].first + 2 * s[i - 1].n : 0);
    IM_COL(s, o->nsnaps, nv, 0);
    IM_COL(s, o->nsnaps, vfirst, i != 0 ? s[i - 1].vfirst + s[i - 1].nv : 0);
    for (i = 0; i < o->nsnaps; i++)
        s[i].callee = last[s[i].fn][2] = im_col_loc(&c, s[i].callee, last[s[i].fn][2]);
    for (i = 0; i < o->nsnaps; i++)
        s[i].thisv = last[s[i].fn][3] = im_col_loc(&c, s[i].thisv, last[s[i].fn][3]);
    PER_FN(4, argc);
    PER_FN(5, dst);
    PER_FN(6, flags);
#undef PER_FN
    /* Pairs of a slot and where its value is: likely the next slot, and where that slot's value was the last time. */
    for (i = 0; i < o->nsnaps && c.ok; i++) {
        c.ok = s[i].n <= o->nwords / 2 && s[i].first <= o->nwords - 2 * s[i].n;
        for (j = 0, at = 0; j < s[i].n && c.ok; j++) {
            k = s[i].first + 2 * j;
            c.ok = !seen[k] && !seen[k + 1];
            seen[k] = seen[k + 1] = 1;
            o->words[k] = im_col(&c, o->words[k], at);
            at = o->words[k] + 1;
        }
    }
    for (i = 0; i < o->nsnaps && c.ok; i++)
        for (j = 0; j < s[i].n; j++) {
            k = s[i].first + 2 * j;
            at = (o->words[k] + 61 * s[i].fn) % IM_LOCS;
            o->words[k + 1] = locs[at] = im_col_loc(&c, o->words[k + 1], locs[at]);
        }
    /* the rest: the fields of objects that are not made */
    for (k = 0, at = 0; k < o->nwords && c.ok; k++)
        if (!seen[k])
            o->words[k] = at = im_col_loc(&c, o->words[k], at);
    IM_COL(o->vobjs, o->nvobjs, shape, i != 0 ? o->vobjs[i - 1].shape : 0);
    IM_COL(o->vobjs, o->nvobjs, n, i != 0 ? o->vobjs[i - 1].n : 0);
    IM_COL(o->vobjs, o->nvobjs, first, i != 0 ? o->vobjs[i - 1].first + o->vobjs[i - 1].n : 0);
    IM_COL(o->vobjs, o->nvobjs, id, i != 0 ? o->vobjs[i - 1].id : 0);
    IM_COL(o->exits, o->nexits, snap, i != 0 ? o->exits[i - 1].snap + 1 : 0);
    for (i = 0; i < o->nexits && c.ok; i++) {
        JSJitExit *e = &o->exits[i];

        e->blame = im_col(&c, e->blame, e->snap < o->nsnaps ? s[e->snap].fn << 16 | (s[e->snap].cur_pc & 0xffff) : 0);
    }
    IM_COL(o->exits, o->nexits, count, 0);
    IM_COL(o->exits, o->nexits, reason, 0);
    IM_COL(o->exits, o->nexits, flags, 0);
    IM_COL(o->sites, o->nsites, snap, i != 0 ? o->sites[i - 1].snap : JN_NONE);
    IM_COL(o->sites, o->nsites, bt, i != 0 ? o->sites[i - 1].bt + 1 : 0);
    IM_COL(o->sites, o->nsites, nmap, 0);
    IM_COL(o->sites, o->nsites, map, i != 0 ? o->sites[i - 1].map + o->sites[i - 1].nmap : 0);
    for (i = 0, at = 0; i < o->nmaps; i++)
        o->maps[i] = at = im_col(&c, o->maps[i], at);
    IM_COL(o->lrelocs, o->nlrelocs, pos, i != 0 ? o->lrelocs[i - 1].pos : 0);
    IM_COL(o->lrelocs, o->nlrelocs, helper, i != 0 ? o->lrelocs[i - 1].helper : 0);
    IM_COL(o->shared, o->nshared, pos, i != 0 ? o->shared[i - 1].pos : 0);
    IM_COL(o->shared, o->nshared, helper, 0);
done:
    free(fn_of);
    free(locs);
    free(seen);
    return c.ok && (r == NULL || !r->bad);
}

static uint64_t im_hash(uint64_t h, const void *p, size_t n)
{
    const uint8_t *q = p;
    uint64_t v;

    for (; n >= 8; n -= 8, q += 8) {
        memcpy(&v, q, 8);
        h = (h ^ v) * 0x9e3779b97f4a7c15u;
        h ^= h >> 29;
    }
    v = n;
    for (; n > 0; n--)
        v = v << 8 | *q++;
    h = (h ^ v) * 0x9e3779b97f4a7c15u;
    return h ^ h >> 32;
}

/* ---- what both sides know ---- */

/* What tells the scripts of a program apart before they were read closely. */
static uint32_t im_head(const JSFunctionBytecode *b) { return js_aot_head(b); }

/* What a function that is in no other one is found by: its outline, and the names and outlines of those directly in it. Programs a
   template makes for eval differ in no more than that. */
static uint32_t im_root_key(JSRuntime *rt, JSFunctionBytecode *b)
{
    uint64_t h = im_head(b);
    int i;

    for (i = 0; i < b->cpool_count; i++) {
        const JSFunctionBytecode *c;
        char name[64];

        if (JS_VALUE_GET_TAG(b->cpool[i]) != JS_TAG_FUNCTION_BYTECODE)
            continue;
        c = JS_VALUE_GET_PTR(b->cpool[i]);
        JS_AtomGetStrRT(rt, name, sizeof(name), c->func_name);
        h = im_hash(h + (uint64_t)i, name, strlen(name));
    }
    return (uint32_t)(h ^ h >> 32);
}

/* Everything the compiler reads of a function that is the same in every run: its instructions, its constants, and what the functions among
   them capture. */
static void im_sig(JSContext *ctx, JSFunctionBytecode *b, JSImSig *s)
{
    uint8_t d[16];
    int i, k;

    js_aot_digest(b, d);
    memcpy(s->d, d, 16);
    for (i = 0; i < b->cpool_count; i++) {
        const JSFunctionBytecode *c;

        if (JS_VALUE_GET_TAG(b->cpool[i]) != JS_TAG_FUNCTION_BYTECODE)
            continue;
        c = JS_VALUE_GET_PTR(b->cpool[i]);
        s->d[0] = im_hash(s->d[0] + (uint64_t)i, &c->closure_var_count, sizeof(c->closure_var_count));
        for (k = 0; k < c->closure_var_count; k++) {
            const JSClosureVar *v = &c->closure_var[k];
            uint32_t w = (uint32_t)v->closure_type | (uint32_t)v->var_idx << 8;

            if (v->closure_type == JS_CLOSURE_ARG || v->closure_type == JS_CLOSURE_LOCAL)
                w |= (uint32_t)b->vardefs[v->closure_type == JS_CLOSURE_ARG ? v->var_idx : b->arg_count + v->var_idx].is_captured << 31;
            s->d[1] = im_hash(s->d[1], &w, 4);
        }
    }
    s->flags = jit_fn_flags(ctx, b, 0);
    s->nargs = b->arg_count;
}

/* The engine's own addresses. 0: there is no such number, or it does not exist here. */
#define IM_LAY_COUNT (16 + JJ_STEP_REGS + JJ_NURSERY_CLASSES + TO_COUNT)
static uint64_t im_lay(const JJLayout *l, uint32_t k)
{
    switch (k) {
    case 1: return (uint64_t)(uintptr_t)l->ctx;
    case 2: return (uint64_t)(uintptr_t)l->p_typeof_tag;
    case 3: return (uint64_t)(uintptr_t)l->fn_apply;
    case 4: return (uint64_t)(uintptr_t)l->p_stack_limit;
    case 5: return (uint64_t)(uintptr_t)l->p_zct_len;
    case 6: return (uint64_t)(uintptr_t)l->p_zct_nobj;
    case 7: return (uint64_t)(uintptr_t)l->p_zct_limit;
    case 8: return (uint64_t)(uintptr_t)l->p_global_obj;
#if QJS_EMBED
    case 9: return (uint64_t)(uintptr_t)l->host_state;
#endif
    }
    if (k >= 16 && k < 16 + JJ_STEP_REGS)
        return (uint64_t)(uintptr_t)((const uint64_t *)l->step_out + (k - 16));
    if (k >= 16 + JJ_STEP_REGS && k < 16 + JJ_STEP_REGS + JJ_NURSERY_CLASSES)
        return l->y_cls == NULL ? 0 : (uint64_t)(uintptr_t)((const uint8_t *)l->y_cls + (k - 16 - JJ_STEP_REGS) * l->y_cls_size);
    if (k >= 16 + JJ_STEP_REGS + JJ_NURSERY_CLASSES && k < IM_LAY_COUNT)
        return l->typeof_str[k - 16 - JJ_STEP_REGS - JJ_NURSERY_CLASSES];
    return 0;
}

/* The layout as far as it is the same in every process. What code relies on it for is a number in the code. */
static void im_plain_layout(JJLayout *o, const JJLayout *l)
{
    uint32_t i;
    uint64_t used = 0;             /* a bit per class of the nursery */

    memcpy(o, l, sizeof(*o));
    /* what lies between the fields may hold anything */
#define GAP(a, b) memset((char *)o + offsetof(JJLayout, a) + sizeof(o->a), 0, offsetof(JJLayout, b) - offsetof(JJLayout, a) - sizeof(o->a))
    GAP(fast_mask, off_arr_values);
    GAP(holey_mask, flag_dda);
    GAP(flag_dda, typeof_str);
    GAP(off_shape_proto, cls_proxy);
    GAP(cls_ta_last, ta_kind);
    GAP(ta_kind, step_out);
    GAP(iter_plain, fn_apply);
    GAP(y_stride, y_head);
    GAP(off_fields, canon_nan);
    memset((char *)(&o->ta_frozen + 1), 0, (size_t)((char *)(o + 1) - (char *)(&o->ta_frozen + 1)));
#undef GAP
    for (i = 1; i <= JJ_PLAIN_ROOM_MAX; i++)
        used |= (uint64_t)1 << y_plain_cls(i);
    used |= (uint64_t)0xff << 5 | (uint64_t)7 << 13 | (uint64_t)1 << Y_CLS_CELL;
    for (i = 0; i < countof(o->y_stride); i++)
        if (!(used >> i & 1))
            o->y_stride[i] = 0, o->y_head[i] = 0;       /* other classes than those of plain objects are there when they were used */
    o->fmt = NULL;
    o->dec = NULL;
    memset(o->typeof_str, 0, sizeof(o->typeof_str));
    memset(o->typeof_tag, 0, sizeof(o->typeof_tag));
    o->p_typeof_tag = NULL;
    o->regexp_keeps = NULL;
    o->iter_plain = 0;              /* code that relies on it says so */
    o->fn_apply = NULL;
    o->slow_jumps = 0;              /* it makes code faster on some processors, and is right on all */
    o->arr_head = 0;                /* has an address; code that is saved does not use it */
#if QJS_EMBED
    o->host_state = NULL;
#endif
    o->ctx = o->step_out = o->p_stack_limit = o->p_zct_len = o->p_zct_nobj = o->p_zct_limit = o->p_global_obj = o->no_text = NULL;
    o->y_cls = o->y_cls != NULL ? (const void *)1 : NULL;
    o->y_site = o->y_epoch = NULL;
    o->objsite = NULL;
}

/* The numbers the compiler needs, and what holds in this context. */
static void im_layout(JSContext *ctx, JSJitJob *job)
{
    JSPlace q;
    JSShapeProperty *qs;

    job->lay = ctx->rt->jit->lay;
    job->lay.ctx = ctx;
    take_nursery(ctx, &job->lay);
    job->lay.p_global_obj = &ctx->global_obj;
#if QJS_EMBED
    job->lay.host_state = ctx->rt->embed.hs;
#endif
    job->lay.no_text = ctx->rt->atom_array[JS_ATOM_empty_string];
    qs = find_own_property(&q, JS_VALUE_GET_OBJ(ctx->function_proto), JS_ATOM_apply);
    job->lay.fn_apply = qs != NULL && !(qs->flags & JS_PROP_TMASK) && js_args_apply_is_builtin(js_place_get(q)) != NULL ? JS_VALUE_GET_OBJ(js_place_get(q)) : NULL;
}

/* What the numbers in a file mean: the same engine, the same processor. */
static uint64_t im_build(void)
{
#ifdef QJS_JIT_BUILD_ID
    static const char when[] = QJS_JIT_BUILD_ID;
#else
    static const char when[] = __DATE__ " " __TIME__;
#endif
    uint64_t h = im_hash(JH_COUNT, when, sizeof(when));

#if defined(__x86_64__)
    h ^= 1;
#endif
    return h;
}

/* A builtin, as far as the compiler makes a difference: the code it has for it, and the engine's JS version. */
static uint32_t im_native(JSContext *ctx, const JSObject *p)
{
#if QJS_EMBED
    if (JS_CLASS(p) == JS_CLASS_HOST_FUNCTION)
        return ~1u;
#endif
    if (JS_CLASS(p) != JS_CLASS_C_FUNCTION)
        return ~0u;
    return (uint32_t)intrin_of(p) | (uint32_t)(self_of(p) + 1) << 8 | (uint32_t)(p->u.cfunc.realm == ctx) << 12 | (uint32_t)jit_native_getter(p) << 13 | (uint32_t)p->u.cfunc.cproto << 16 |
           (uint32_t)(p->u.cfunc.cproto == JS_CFUNC_field ? p->u.cfunc.magic : p->u.cfunc.length) << 24;
}

#if QJS_EMBED
/* The types of entry `i` of a host function, and what else code has in it as a number. */
static uint32_t im_host_types(const QJSHostFn *fn, uint32_t i)
{
    const QJSFastFn *q = &fn->fast[i];
    uint32_t what[2] = { (uint32_t)q->result | (uint32_t)q->n_args << 8 | (uint32_t)q->int64_as_bigint << 16, fn->receiver != NULL ? fn->receiver->depth + 1 : 0 };
    uint64_t h = im_hash(im_hash(IE_HOST, what, sizeof(what)), q->args, q->n_args);

    return (uint32_t)(h ^ h >> 32);
}

/* Where host function `p` keeps the address of an entry, its own data, and the template it wants: x is 0, 1 or 2, and 4 for each entry before this. */
static const void *im_host(const JSObject *p, uint32_t x)
{
    const QJSHostFn *fn = p->u.host_fn.fn;

    return (x & 3) == 0 ? (const void *)&fn->fast[x >> 2].address : (x & 3) == 1 ? (const void *)&fn->data : (const void *)&fn->receiver;
}
#endif

/* Of a getter that reads a field: which. The number of its class depends on the order in which the embedder made its classes. */
static uint32_t im_field(const JSObject *p)
{
    return JS_CLASS(p) == JS_CLASS_C_FUNCTION && p->u.cfunc.cproto == JS_CFUNC_field ? (uint32_t)(uintptr_t)p->u.cfunc.c_function.generic : 0;
}

/* The instruction at `at`, which is at `from` in memory, loads the entry that is at `to`. */
static int jk_link(uint8_t *at, int64_t from, int64_t to)
{
#if defined(__x86_64__)
    int32_t d = (int32_t)(to - (from + 4));

    memcpy(at, &d, 4);
#else
    uint32_t r = *at & 31, w[2];
    int64_t d = (to >> 12) - (from >> 12);

    if (d >= 1 << 20 || d < -(1 << 20))
        return 0;
    w[0] = 0x90000000u | ((uint32_t)d & 3) << 29 | ((uint32_t)(d >> 2) & 0x7ffff) << 5 | r;     /* adrp r, entry */
    w[1] = 0xf9400000u | (uint32_t)((to & 4095) >> 3) << 10 | r << 5 | r;                       /* ldr r, [r, its place in the page] */
    memcpy(at, w, 8);
#endif
    return 1;
}

/* The same for a table right behind the code, wherever both will be. */
static int jk_link_near(uint8_t *code, uint32_t at, uint32_t entry)
{
#if defined(__x86_64__)
    return jk_link(code + at, at, entry);
#else
    int32_t d = (int32_t)(entry - at);
    uint32_t r = code[at] & 31, w[2];

    if (d >= 1 << 20)
        return 0;
    w[0] = 0x10000000u | ((uint32_t)d & 3) << 29 | ((uint32_t)d >> 2 & 0x7ffff) << 5 | r;       /* adr r, entry */
    w[1] = 0xf9400000u | r << 5 | r;                                                            /* ldr r, [r] */
    memcpy(code + at, w, 8);
    return 1;
#endif
}

/* A call of a shared routine, at `from`. */
static int im_call_shared(uint8_t *at, int64_t from, int64_t to)
{
#if defined(__x86_64__)
    int32_t d = (int32_t)(to - (from + 4));

    memcpy(at, &d, 4);
#else
    int64_t d = (to - from) >> 2;
    uint32_t w;

    if (d >= 1 << 25 || d < -(1 << 25))
        return 0;
    w = 0x94000000u | ((uint32_t)d & 0x3ffffffu);
    memcpy(at, &w, 4);
#endif
    return 1;
}

/* Several shapes may say the same: a property's flags are changed in place, for one. */
static int im_same_shape(JSShape *a, JSShape *b)
{
    const JSShapeProperty *p = get_shape_prop(a), *q = get_shape_prop(b);
    int i;

    if (a->proto != b->proto || a->prop_count != b->prop_count || a->prop_size != b->prop_size || !shape_same_kind(a, b) || a->deleted_prop_count != 0 || b->deleted_prop_count != 0)
        return 0;
    for (i = 0; i < a->prop_count; i++)
        if (p[i].atom != q[i].atom || p[i].flags != q[i].flags)
            return 0;
    return 1;
}

/* ---- records take less room ---- */

/* Runs of bytes that were there before: a byte with the number of new bytes (3 bits), the length of the run less 2 (4 bits) and whether its
   distance takes one byte or two; a number that has all bits set goes on in bytes, the last of which is not 255; the new bytes; the distance
   less 1. The end is where the length says it is. */
static int im_lz_len(JSJitBuf *b, uint32_t n)
{
    for (; n >= 255; n -= 255)
        if (!im_put(b, "\377", 1))
            return 0;
    uint8_t c = (uint8_t)n;
    return im_put(b, &c, 1);
}

static int im_lz_put(JSJitBuf *b, const uint8_t *lit, uint32_t nlit, uint32_t len, uint32_t dist)
{
    uint32_t m = len - 2, far = dist > 256;
    uint8_t h = (uint8_t)((nlit < 7 ? nlit : 7) << 5 | (m < 15 ? m : 15) << 1 | far), d[2] = { (uint8_t)(dist - 1), (uint8_t)((dist - 1) >> 8) };

    return im_put(b, &h, 1) && (nlit < 7 || im_lz_len(b, nlit - 7)) && (m < 15 || im_lz_len(b, m - 15)) && im_put(b, lit, nlit) && im_put(b, d, 1 + far);
}

#define IM_LZ_BITS 13
#define IM_LZ_TRIES 128
/* Add the packed form of `n` bytes at `p`. */
static int im_lz(JSJitBuf *b, const uint8_t *p, uint32_t n)
{
    uint32_t *head = calloc((size_t)1 << IM_LZ_BITS, 4), *prev = malloc(((size_t)n + 1) * 4), i = 0, at = 0, k, t;
    int ok = head != NULL && prev != NULL;

    while (ok && i < n) {
        uint32_t len = 0, dist = 0, best = 0;

        if (i + 3 <= n) {
            for (k = head[(p[i] | p[i + 1] << 8) * 40503u >> (32 - 16) & ((1u << IM_LZ_BITS) - 1)], t = 0; k != 0 && t < IM_LZ_TRIES && i - (k - 1) <= 65536; k = prev[k - 1], t++) {
                uint32_t l = 0, d = i - (k - 1), gain;

                while (i + l < n && p[k - 1 + l] == p[i + l])
                    l++;
                gain = l < 2 ? 0 : l - (d > 256);
                if (gain > best) {
                    best = gain;
                    len = l;
                    dist = d;
                }
            }
        }
        if (best < 3) {
            len = 1;
            best = 0;
        } else {
            ok = im_lz_put(b, p + at, i - at, len, dist);
            at = i + len;
        }
        for (; len != 0; len--, i++)
            if (i + 3 <= n) {
                k = (p[i] | p[i + 1] << 8) * 40503u >> (32 - 16) & ((1u << IM_LZ_BITS) - 1);
                prev[i] = head[k];
                head[k] = i + 1;
            }
    }
    /* what is left has no run behind it: its distance is never read */
    ok = ok && (at == n || im_lz_put(b, p + at, n - at, 2, 1));
    free(head);
    free(prev);
    return ok;
}

/* The other way; 0 when it is not `n` bytes long. */
static int im_unlz(const uint8_t *q, uint32_t len, uint8_t *to, uint32_t n)
{
    const uint8_t *e = q + len;
    uint32_t i = 0, h, l, m, d;

    while (i < n) {
        if (q >= e)
            return 0;
        h = *q++;
        l = h >> 5;
        m = h >> 1 & 15;
        if (l == 7)
            do {
                if (q >= e)
                    return 0;
                l += *q;
            } while (*q++ == 255);
        if (m == 15)
            do {
                if (q >= e)
                    return 0;
                m += *q;
            } while (*q++ == 255);
        if (l > n - i || l > (size_t)(e - q))
            return 0;
        memcpy(to + i, q, l);
        i += l;
        q += l;
        if (i == n)
            return 1;
        if ((size_t)(e - q) < 1 + (h & 1))
            return 0;
        d = q[0] + 1u + (h & 1 ? q[1] << 8 : 0);
        q += 1 + (h & 1);
        m += 2;
        if (d > i || m > n - i)
            return 0;
        for (; m != 0; m--, i++)
            to[i] = to[i - d];
    }
    return 1;
}

/* ---- regexps ---- */

#define JIT_RX_HOT  100         /* characters matched against before a pattern is compiled, */
#define JIT_RX_HOT_BYTE 8       /* and per byte of its bytecode */
#define JIT_RX_MAX  1024        /* patterns remembered */

typedef struct JSJitRx {
    LreAotEntry e;              /* first: what the matcher's caller holds */
    struct JSJitRx *next;       /* of the same slot of JSJit.rx_tab; or no longer used, in JSJit.rx_dead */
    uint64_t hash;
    uint8_t *bc;                /* a copy of the program it was made for */
    uint32_t bc_len, uses;      /* analyses that name it */
    uint32_t heat;              /* characters of the subjects matched so far */
    uint8_t made;               /* a bit per kind of subject (8, 16 bits): compiled, or found to be impossible; code[] says which */
    uint8_t *code[2];
    uint8_t sought, kept;       /* the same bits: looked for in the code compiled ahead of time; found there */
    uint32_t len[2];
    void *data[2];
} JSJitRx;

JS_RARE_BEGIN
#include "quickjs-jit-image-make.inc"
JS_RARE_END
#include "quickjs-jit-image-use.inc"
