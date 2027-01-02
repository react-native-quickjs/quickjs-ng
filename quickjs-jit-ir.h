/*
 * JIT for the register VM: the data the optimizer reads, its graph, and what it produces.
 *
 * The optimizer's files (quickjs-jit-*.c) see this header and the opcode list, never the engine's structs: everything they need to know
 * about those is in JJLayout. That is what lets them run on another thread. They read no object, count nothing and call no engine
 * function; addresses in the input are only copied into the code.
 */
#ifndef QUICKJS_JIT_IR_H
#define QUICKJS_JIT_IR_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <string.h>
#include "quickjs-jit.h"
#include "quickjs.h"
#include "quickjs-regvm.h"
#if defined(_WIN32)
/* words of 16-bit compilers that <windows.h> defines as nothing */
#undef near
#undef far
#endif

#ifndef likely
#define likely(x) __builtin_expect(!!(x), 1)
#endif
#ifndef unlikely
#define unlikely(x) __builtin_expect(!!(x), 0)
#endif

/* ---- limits ---- */
#define JJ_MAX_NODES        20000
#define JJ_MAX_BLOCKS       2000
#define JJ_MAX_LOOP_DEPTH   8
/* an offset of a slot fits a load of arm64, whose scratch register may be what is stored */
#define JJ_MAX_SLOTS        3500
#define JJ_MAX_CODE         (512 * 1024)
#define JJ_ARENA_CAP        (8u << 20)          /* only what a compile uses is ever there; a function of 35 KB with others built in takes 5 MB */
#define JJ_OPT_MAX_LEN      65000   /* bytes of register bytecode the optimizer accepts: an instruction number has 16 bits */
#define JJ_BASE_MAX_LEN     65536
#define JJ_INL_ALWAYS       40
#define JJ_ONCE             16      /* a branch that ran more often than this repeats; see branch */
#define JJ_INL_AROUND       0.1     /* what a call costs the code around it, each time that runs, against the call itself */
#define JJ_INL_WITHIN       0.01    /* what the callee's instructions gain from what is known where it is called, each time one runs */
#define JJ_INL_WHOLE        1e-4    /* the same for all the code around the call: the more of the run it is, the larger it may get */
#define JJ_INL_TINY         12      /* the call would be as large */
#define JJ_INL_MAX          340
#define JJ_INL_CTOR         700     /* a constructor without a loop: most of it are stores that become part of the allocation */
#define JJ_INL_SELF         1200    /* the JS version of a builtin, with loops around the function it is given */
#define JJ_INL_WATCHED      850     /* of a function that was watched only the part that ran counts, against the limits above */
#define JJ_INL_TOTAL        3400
#define JJ_INL_LOOP         300
#define JJ_INL_DEPTH        10
#define JJ_MAX_VOBJ         32                  /* at one time */
#define JJ_MAX_VIDS         255                 /* in one graph */
#define JJ_MAX_VFIELDS      30                  /* and the two other arguments of the helper that makes the object: JJ_MAX_CALL_ARGS */
#define JJ_MAX_FNS          64
#define JJ_MAX_CALL_ARGS    32
#define JJ_MAX_BUILD_TRIES  8

/* ---- values: the engine's one-word layout ---- */
#define JJ_TAG_OBJECT       0
#define JJ_TAG_ROPE         3
#define JJ_TAG_STRING       4
#define JJ_TAG_SYMBOL       5
#define JJ_TAG_BIGINT       6
#define JJ_TAG_COUNTED_END  7       /* tags below this one are reference counted */
#define JJ_ARRAY_EMPTY 4            /* elements that `[]` has room for */
/* js_prop_next_size: how large an object's fields are after `size` when it gets `n` of them */
static inline uint32_t jj_next_size(uint32_t size, uint32_t n)
{
    uint32_t r = size + 1 > n ? size + 1 : n;

    if (r > 63)
        return size * 2 > n ? size * 2 : n;
    return r <= 8 ? (r + 1) & ~1u : r <= 12 ? 12 : r <= 16 ? 16 : r <= 24 ? 24 : r <= 31 ? 31 : r <= 47 ? 47 : 63;
}

#define JJ_PLAIN_ROOM_MAX 63        /* fields an object made here has room for at most */
#define JJ_TAG_INT          7
#define JJ_TAG_BOOL         8
#define JJ_TAG_NULL         9
#define JJ_TAG_UNDEFINED    10
#define JJ_TAG_UNINIT       11
#define JJ_TAG_CURSOR       12      /* in place of the `next` method: an array or string walked by its index */
#define JJ_TAG_EXCEPTION    13
#define JJ_TAG_SHORTBIG     14
#define JJ_TAG_DOUBLE       15      /* this and above */
#define JJ_VAL(tag, v)      (((uint64_t)(tag) << 48) | (uint32_t)(v))
#define JJ_UNDEFINED        JJ_VAL(JJ_TAG_UNDEFINED, 0)
#define JJ_NULL             JJ_VAL(JJ_TAG_NULL, 0)
#define JJ_TRUE             JJ_VAL(JJ_TAG_BOOL, 1)
#define JJ_FALSE            JJ_VAL(JJ_TAG_BOOL, 0)
#define JJ_UNINIT           JJ_VAL(JJ_TAG_UNINIT, 0)
#define JJ_EXCEPTION        JJ_VAL(JJ_TAG_EXCEPTION, 0)

/* Sets of possible JS types. */
enum {
    JT_INT = 1, JT_DBL = 2, JT_BOOL = 4, JT_NULL = 8, JT_UNDEF = 16, JT_OBJ = 32, JT_STR = 64, JT_OTHER = 128, JT_UNINIT = 256,
    JT_NUM = JT_INT | JT_DBL, JT_NULLISH = JT_NULL | JT_UNDEF, JT_ANY = 255, JT_ALL = 511,
    JT_COUNTED = JT_OBJ | JT_STR | JT_OTHER,
    JT_CELL = 512,                  /* no JS value: the home of a variable a closure has captured (JSVarRef); alone, and always R_OBJ */
};

/* ---- feedback: one byte per bytecode address ---- */
enum {
    JF_FLOAT = 1,       /* a double was seen or produced */
    JF_NONNUM = 2,      /* an operand was not a number */
    JF_OVERFLOW = 4,    /* an int result did not fit, or was -0 */
    JF_RAN = 8,         /* the out-of-line path ran */
    JF_SHAPE = 16,      /* a shape, class or callee check failed */
    JF_BOUNDS = 32,     /* an index was out of range, or a hole was read */
    JF_REFS = 32,       /* of an operator: an operand was an object, a string or a BigInt, or it is not known what it was */
    JF_HOIST = 64,      /* a check moved out of this loop failed */
    JF_TYPE = 128,      /* a value had another type than expected */
};
/* At a conditional branch the byte at its address (JF_RAN) and the next one say which way it went. */
#define JJ_LEN_NAME 254             /* ... the property `length` of any other object, as noted in the JJAcc there; typed arrays of several classes too */
#define JJ_LEN_TA 2                  /* the kinds of get_length: 0 an array, 1 a string, from 2 on the typed array classes */
#define JF_BR_TAKEN(fb, pc)  ((fb)[pc] & JF_RAN)       /* a compare keeps the kinds of its operands in the other bits */
#define JF_BR_NEXT(fb, pc)   ((fb)[(pc) + 1])

/* ---- arena: mapped memory of its own, so compiling never triggers a collection ---- */
typedef struct JJArena {
    uint8_t *base;
    size_t used, top, cap, low;          /* zeroed memory grows from the start, the rest from the end */
    int oom;
    size_t dirty;                   /* below this, memory may hold what an earlier compile wrote */
    JSJitHost *host;                /* NULL: the system */
    size_t counted;                 /* what the host knows of */
} JJArena;
int jj_arena_init(JJArena *a, JSJitHost *host);
void jj_arena_free(JJArena *a);
int jj_arena_init_cap(JJArena *a, size_t cap, JSJitHost *host);
void jj_arena_count(JJArena *a);               /* tells the host how much was touched */
void jj_arena_reset(JJArena *a);
void *jj_alloc_raw(JJArena *a, size_t n);
void *jj_alloc(JJArena *a, size_t n);          /* zeroed; NULL and a->oom past the cap */

/* ---- the input ---- */
typedef struct JJShape {
    const void *sh;
    const void *proto;
    uint32_t nprops;
    uint16_t ysite;                 /* where the nursery counts its objects, or 0 */
    uint8_t want;                   /* the room its objects turned out to need */
    uint8_t made;                   /* out: the code makes some */
    uint32_t psize;                 /* fields an object of it has room for */
    uint32_t at;                    /* the place of its first property (JJ_AWAY), the others follow 8 apart */
    uint32_t next;                  /* one more than the next shape with the same hash in JSJitJob.shape_at, or 0 */
} JJShape;
/*
 * A property's place: bytes from the object. The lower bits say that the object has outgrown its block; then its first property's place holds the address
 * that the rest counts from. JJ_AWAY_FN: of an object that is not an ordinary one, whose properties begin elsewhere. Bit 0 belongs to who uses it.
 */
#define JJ_AWAY         2
#define JJ_AWAY_FN      4
#define JJ_NOWHERE      0xffffffffu
/* With QJS_FIELD4: the properties are words of 32 bits. Their places are counted as if they were 8 apart here, too: only the machine code has them where they are */
#define JJ_NARROW       0x40000000u
/* What such a word is for the value `v` (js_value_word); 0: `v` has none */
static inline int jj_word(uint64_t v, uint32_t *w)
{
    const uint32_t tag = (uint32_t)(v >> 48);

    if (tag == JJ_TAG_INT) {
        *w = (uint32_t)v << 1 | 1;
        return (int32_t)*w >> 1 == (int32_t)(uint32_t)v;
    }
    if (tag == JJ_TAG_OBJECT || tag == JJ_TAG_ROPE || tag == JJ_TAG_STRING) {
        *w = (uint32_t)v | (tag == JJ_TAG_OBJECT ? 0 : tag == JJ_TAG_STRING ? 2 : 4);
        return (v & 0xffff00000007ull) == 0;
    }
    *w = (tag - JJ_TAG_BOOL) << 4 | ((uint32_t)v & 1) << 3 | 6;
    return tag >= JJ_TAG_BOOL && tag <= JJ_TAG_UNINIT;
}
#define JJ_OFF(aux)     ((int32_t)((aux) & ~(JJ_NARROW | 7u)))
/* Which field of an ordinary object that has them inside; a large number for others */
#define JJ_FIELD(lay, off) (((off) & 7) != 0 ? 0xffffffu : ((uint32_t)JJ_OFF(off) - (uint32_t)(lay)->off_fields) / 8)

enum { JP_EMPTY = 0, JP_OWN = 1, JP_PROTO = 2, JP_OWN_W = 3, JP_ADD_W = 4, JP_PROTO2 = 5, JP_GLOBAL = 6,
       JP_GETTER = 7,               /* `val` is the getter, on the watched prototype chain */
       JP_ABSENT = 8,               /* no object of the chain has the property, and gaining it is reported */
       JP_STR = 9,                  /* `val` is what String.prototype has, watched; the receiver is a string */
       JP_NUM = 11,                 /* the same of Number.prototype, for a number */
       JP_GET_OWN = 13, JP_SET_OWN = 14,    /* an accessor of the receiver itself, read from the property at `off`: many objects of the shape, each
                                       with its own closure of `valbc` */
       JP_SETTER = 12,              /* a store: `val` is the setter, on the watched prototype chain */
       JP_OBJ = 10 };               /* `val` is what `holder` has, watched; the receiver is that object, such as Math */

typedef struct JJPicWay {
    uint8_t kind;
    uint8_t watched;                /* `val` is the holder's value, and a change to it is reported; of an add: a definition, which does not
                                       look at the prototypes */
    uint32_t off;                   /* byte offset in the property array */
    int32_t shape;                  /* index in shapes */
    int32_t hshape;                 /* the holder's shape, or the shape after an add; -1: none */
    int32_t mshape;                 /* the prototype between receiver and holder, for JP_PROTO2; -1: none */
    const void *holder;
    const void *mid;
    uint64_t val;                   /* the holder's value when the snapshot was taken */
    const void *valbc;              /* its bytecode, when it is a function */
    uint8_t own;                    /* a getter of the receiver itself, which is `holder`: the exports of a bundled module */
    uint8_t used;
    uint32_t atom;                  /* the property, where the way is not about the receiver alone */
    uint32_t nat;                   /* a getter that is a C function: how it is called, NK_* */
    uint32_t field;                 /* of NK_FIELD: the class, and in the lower 16 bits the offset in what an object of it stands for */
} JJPicWay;
/* The builder marks what it takes from its input. Code for another process is built from such things only as that process can make sure of,
   and those nobody looked at need not be. */
#define JJ_USE(p, bits) (*(uint8_t *)(uintptr_t)&(p)->used |= (bits))
enum { JU_ANY = 1, JU_DIRECT = 2, JU_MAKE = 4, JU_ISHAPE = 8, JU_LIST = 16, JU_TPL = 32 };

typedef struct JJSite {
    uint8_t n, mega, nmore;
    uint8_t open;                   /* it met others that are not named here */
    uint8_t used;
    JJPicWay w[4];
    int32_t more[8];                /* further shapes that lead to the getter all of `w` have */
} JJSite;

/* `super.name` at `pc`: always the same object was asked, and the way (JP_OBJ) says what it has; `mid` is the name. */
typedef struct JJSuper { uint32_t pc; JJPicWay w; } JJSuper;

/* An access without an inline cache of its own, as the profiler saw it: a private member, or the definition of a property. */
typedef struct JJAcc {
    uint32_t pc;
    uint64_t key;                   /* the private name, or the function whose brand is looked for; 0: none. Of a store to a global: the
                                       address of its value */
    JJSite s;
    uint8_t used;
    uint8_t nmap;                   /* of `{...x}` and Object.assign: the fields of the object after it, and where each comes from: 256 times which */
    const uint16_t *map;            /* object, plus the number of the field in it. 0 is the object filled, s.w[0] its shape before and after; 1 and
                                       on are those copied, or for `{...x}` x and the object whose names are left out */
} JJAcc;

/* The constant fields a class's field initializer defines: from[k] is the shape before, to[k] the one after. */
typedef struct JJTpl {
    uint32_t n;
    const uint64_t *vals;
    int nc;
    int32_t from[2], to[2];
} JJTpl;

enum { TA_U8C, TA_I8, TA_U8, TA_I16, TA_U16, TA_I32, TA_U32, TA_F32, TA_F64, TA_NONE };
enum { JC_NONE, JC_JS, JC_NATIVE };
enum {
    JI_NONE, JI_FLOOR, JI_CEIL, JI_TRUNC, JI_ROUND, JI_ABS, JI_SQRT, JI_MIN, JI_MAX, JI_IMUL, JI_POW, JI_CHARCODEAT, JI_ISARRAY,
    JI_CODEPOINTAT, JI_CHARAT, JI_STRAT, JI_AT, JI_FROMCHARCODE, JI_CLZ32, JI_OBJIS, JI_ASSIGN, JI_PARSEINT, JI_PUSH, JI_POP, JI_FNCALL, JI_ARRAY, JI_MAPGET, JI_MAPHAS, JI_HASOWN, JI_HASOWNOF, JI_GENNEXT, JI_MAPNEXT, JI_SETNEXT, JI_REMATCH, JI_RERUN, JI_REPLACE, JI_SLICE, JI_SPLICE, JI_CONCAT, JI_INDEXOF, JI_SHIFT, JI_SUBSTR, JI_STRHAS, JI_ISINT, JI_ISSAFE, JI_ISNAN, JI_ISFINITE, JI_GISNAN, JI_GISFINITE, JI_BIGUINT, JI_BIGINT,
    JI_DVGET, JI_DVGET_END = JI_DVGET + TA_F64 - TA_I8, JI_DVSET, JI_DVSET_END = JI_DVSET + TA_F64 - TA_I8,     /* of a DataView, by the kind of number */
    JI_BOOLEAN,
    JI_F1, JI_F2,                   /* any other builtin on one or two doubles, called through its function object */
    JI_FNAPPLY, JI_REFLAPPLY,       /* Function.prototype.apply and Reflect.apply */
};

/* How a C function is called with no helper in between: the kind, from bit 8 how many arguments it is sure to be able to read, and from bit
   16 the class whose function is called, for NK_CLASS. 0: only the engine knows. */
#define JJ_DST_NONE 0xffffu          /* JJSnap.dst: nobody wants the result, as that of a setter */
enum { NK_NONE, NK_GENERIC, NK_GENERIC_MAGIC, NK_FUNC, NK_FUNC_MAGIC, NK_GETTER, NK_GETTER_MAGIC, NK_CLASS,
       NK_SETTER, NK_SETTER_MAGIC, NK_NEW, NK_NEW_MAGIC,          /* the last two: called by `new`, with the function as new.target */
       NK_VIEWLEN, /* of a getter: the bytes of a DataView that has some */
       NK_TALEN,   /* of a getter: the length of a typed array; from bit 8 its class, counted from cls_ta_first */
       NK_FAST,    /* a host function, through an entry with C types if the values have them; from bit 16 its number in JJInput.fasts */
       NK_FIELD };                   /* not called: it reads a field, JJPicWay.field. Bits 8 to 15: what the field holds, TA_*, or TA_NONE for a byte that
                                        is a boolean */

#if QJS_EMBED
/* An entry with C types that a host function has (QJSFastFn of quickjs-embed.h, whose types have the same numbers). */
enum { JFT_VOID, JFT_BOOL, JFT_U8, JFT_I32, JFT_U32, JFT_I64, JFT_U64, JFT_F32, JFT_F64, JFT_PTR, JFT_VALUE, JFT_STRING, JFT_OPTIONS };
typedef struct JJFast {
    const void *address;            /* where its address is kept */
    const void *data;               /* the value the host gave the function */
    const void *receiver;           /* the template `this` has to come from, or NULL */
    const void *receiver_at;        /* where the function keeps that */
    uint32_t depth;                 /* of that */
    uint8_t result, n, nvalues;     /* JFT_*; the C arguments; those of the call in JS, which come after `this` */
    uint8_t bigint;                 /* its 64-bit integers are BigInts in JS */
    uint16_t stack;                 /* bytes of arguments that C wants on the stack, a multiple of 16 */
    uint16_t room;                  /* words it needs besides its arguments as values: those bytes, and what is kept behind the values */
    uint8_t args[JJ_MAX_CALL_ARGS + 2];
    int16_t at[JJ_MAX_CALL_ARGS + 2];       /* the number of the argument's register among those of its kind, or JJ_FAST_STACK + where on the stack it is */
} JJFast;
void jj_fast_places(JJFast *f);     /* fills in `at` and `stack` */
#define JJ_FAST_STACK   256
#define JJ_MAX_FAST     256
#define JJ_FAST_EACH    64          /* entries of one function that are looked at */
#define JJ_FAST_AREA    64          /* what such a call needs behind its arguments, without the strings */
#define JJ_FAST_BOXED(f) ((f)->result == JFT_PTR || ((f)->bigint && ((f)->result == JFT_I64 || (f)->result == JFT_U64)))   /* the result may become an object */
#endif

typedef struct JJCallee {
    const void *obj;                /* the bytecode of a JS function, the function object of a native one */
    int32_t fn;                     /* index in fns, or -1: known but not available for inlining */
    uint8_t kind, intrin;
    uint16_t nargs;
    uint32_t nat, natnew;           /* a C function: NK_*, and how `new` calls it */
    uint8_t direct;                 /* may be called through jit_nat with exactly nargs arguments */
    uint8_t asks;                   /* it looks at new.target */
    uint8_t make;                   /* so may `new` of it, with the object made by the caller; 2: and what it returns is never an object */
    /* a constructor: the one function object seen, and the shape its instances start with; its `prototype` is watched */
    const void *fobj;
    int32_t ishape;                 /* -1: unknown */
    uint8_t icap;                   /* fields its instances have room for */
    /* a native function: the bytecode of the function it was given (its first argument, or `this` of Function.prototype.call), the
       engine's own JS version of an array builtin and its number in fns, and where a double function's address is kept */
    const void *extra;
    const void *selfobj;
    const void *only;               /* the only function object made of the JS function, or NULL */
    int32_t selffn;                 /* -1: none */
    uint8_t own;                    /* Function.prototype.call: of Object.prototype.hasOwnProperty, so far */
    uint8_t selfplain;              /* the function it was given does not look at `this`: a second argument of an iterating method says nothing */
    uint8_t selfargs, selfchk;      /* arguments the JS version is for, 2 and 3: reduce and reduceRight; it fills an array made before it starts (JH_ARR_PRISTINE, JH_ARR_LIKE) */
    const void *cfn;
    const struct JJBound *bound;    /* of a bound function: what a call of it comes to; or NULL */
    const struct JJCall *given;     /* `call`, `apply` and Reflect.apply: the functions they were given; or NULL */
    const JJTpl *tpl;               /* a field initializer that only defines constants; or NULL */
#if QJS_EMBED
    uint16_t fast, nfast;           /* a host function's entries with C types, in JJInput.fasts */
#endif
    uint8_t used;
} JJCallee;

/* A call of a bound function, seen through to the end: `call` and `apply` that are bound to a function are left out, too. `to` is called with
   `thisv`, or with argument number `first` (from 1) as `this`; its arguments are `v`, then those of the call from number `drop` on, or, if `spread`
   is not 0, the elements of the array that is argument number `spread`. */
#define JJ_BOUND_ARGS       8
typedef struct JJBound {
    JJCallee to;
    const void *fn;                 /* the function object of `to` */
    uint64_t thisv, v[JJ_BOUND_ARGS];
    uint8_t first, drop, n, spread;
} JJBound;

#define JC_WAYS 4                   /* functions told apart at a call */
#define JC_MANY (JC_WAYS + 1)
typedef struct JJCall {
    uint32_t pc;
    uint8_t n;                      /* targets seen, or JC_MANY */
    uint8_t used;
    uint8_t list;                   /* of JJCallee.given: one more than the elements of the array that held the arguments; 0 or 255: unknown */
    JJCallee t[JC_WAYS];
} JJCall;

enum {
    JFN_STRICT = 1, JFN_CTOR = 2,   /* starts with check_ctor: cannot be called without `new` */
    JFN_LIGHT = 4,                  /* can run on a light frame, so an exit can rebuild it as an inlined level */
    JFN_AOT = 8,                    /* runs as AOT code: an empty site means unknown, not never run */
    JFN_LOOP = 16,
    JFN_SELF = 32,                  /* the engine's JS version of a builtin: no feedback, always worth inlining */
    JFN_DIRECT = 64,                /* may be called through its native entry */
    JFN_DERIVED = 256,              /* the constructor of a derived class: super() makes the object */
    JFN_MADE = 512,                 /* the code runs it on function objects it makes itself, without a look at what they are */
    JFN_GEN = 1024,                 /* a generator: what a `yield*` steps may stand where an iterable does */
    JFN_ASYNC = 2048,               /* an async function: a call of it gives a promise, not what the body returns */
    JFN_FRAME = 128,                /* can run on a frame with a control stack and captured variables: so can an exit rebuild it */
};

/* A function another one makes with make_closure. */
typedef struct JJClos {
    uint32_t pool;                  /* number of its bytecode among the maker's constants */
    const void *b;
    uint32_t ncv, own;              /* captured variables; those of them that are the maker's own */
    int32_t *cv;                    /* per captured variable: which one of the own ones, or ~ the maker's captured variable it is */
    uint16_t *src;                  /* per own one: VARB + the maker's variable, or ARGB + its argument */
    /* what a nursery object of it starts with; cls 0: the engine makes it */
    struct { uint64_t word, name, realm; const void *shape; uint32_t len, site; uint8_t cls, room, proto; } y;
    uint8_t wr;                     /* does it, or a function inside it, assign to one of them? 0: not looked at yet, 1: no, 2: yes */
} JJClos;
#define VARB 0x4000                 /* a variable in the lists of RW */
#define ITERB 0x5000                /* what the frame's control stack holds of an open for-of: three each, see JJScan.iw */
#define ARGB 0x6000                 /* an argument */
#define THISB 0x7000                /* `this`, which is only followed as far as whether it is read again */

struct JJScan;
/* What typeof can say. */
enum { TO_NUMBER, TO_STRING, TO_UNDEFINED, TO_OBJECT, TO_FUNCTION, TO_BOOLEAN, TO_SYMBOL, TO_BIGINT, TO_COUNT };

/* An atom an instruction names as a value, and its string, which lives as long as the bytecode. By address. */
typedef struct JJAtomV { uint32_t pc; uint64_t v; } JJAtomV;

typedef struct JJFn {
    const void *b;                  /* JSFunctionBytecode */
    const uint8_t *code;            /* a copy: the interpreter rewrites opcode bytes in place */
    const struct JSJitAt *at;       /* used while the snapshot is taken only: the function has it */
    uint32_t len, nregs, nargs, nvars, nsites, npool, flags;
    JJSite *sites;
    const uint8_t *fb;              /* len + 1 bytes */
    const uint8_t *fbx;             /* at a loop's header: 1, a variable did not have the type the loop gives it; 2, nor a value as good; 8, it was watched; 4, a range tested
                                       before the loop for an index that moves along with its counter was not inside the array */
    JJCall *calls;
    uint32_t ncalls;
    JJAcc *accs;
    uint32_t naccs;
    JJSuper *supers;
    uint32_t nsupers;
    const JJAtomV *atomv;
    uint32_t natomv;
    const uint64_t *pool;           /* constants; the snapshot holds references to them */
    const int32_t *tmpl;            /* shape index of every object literal template, or -1 */
    uint32_t ntmpl;
    const uint8_t *varmem;          /* one byte per variable: it is captured by a closure and lives in the frame's memory; or NULL */
    const uint8_t *argcap;          /* the same per argument */
    JJClos *clos;                   /* the functions it makes */
    uint32_t nclos;
    uint32_t ncells;                /* variables it captures */
    struct JJScan *scan;            /* made by the builder */
    uint32_t nenv;                  /* values the builder follows: registers, variables, arguments, open iterators */
    uint8_t used;
    uint8_t *tmused;                /* per object literal template; or NULL */
    uint8_t argset, argmem;         /* an argument is assigned to; other instructions look at the frame's copy of the arguments */
    uint32_t *cnt;                  /* how often each instruction ran, when that is known or found out (JJInput.count); or NULL */
    double weight;                  /* the sum of them */
    double inside;                  /* which part of its runs the copies built into this code are */
    uint32_t ran;                   /* bytes of the instructions that ran, as far as the feedback tells: jb_ran_size */
    uint8_t ranloop;                /* a loop is among them */
} JJFn;
/* In place of an address to go on at: the function only returns what its last call gave. */
#define JJ_PC_RETURN 0xffffffffu

#define JJ_CLS_CELL 28              /* the class of captured variables' cells */
#define JJ_CLS_WIDE 41              /* the classes of objects with up to 47 and 63 fields */
#define JJ_NURSERY_CLASSES 43       /* as many as the engine has */

#define JJ_MAX_OPERANDS 10
/* How the operands of an opcode are read: how many, the size of the instruction, and for each its place and kind (jj_decode_init). */
typedef struct JJDec { uint8_t n, size, at[JJ_MAX_OPERANDS], kind[JJ_MAX_OPERANDS]; } JJDec;

/* Struct offsets, class numbers and addresses. */
typedef struct JJLayout {
    const char *const *fmt;                     /* operand format of each opcode */
    uint32_t nfmt;                              /* how many opcodes it has */
    const struct JJDec *dec;                    /* the same for quick reading */
    uint8_t opsize[256];                        /* 0: no format */
    uint8_t narrow[256];
    uint32_t atom_length, atom_done, atom_value;    /* the names `length`, `done` and `value` */
    int32_t off_shape, shape32, small_head, off_bsi, off_class, off_flags, off_rc, off_parked, parked_bit, more_bit, off_fast_byte;
    int32_t one_head;                           /* the shape's address is in one word with the flags, in front of the object, and the class is the shape's */
    uint32_t shape_mask, arr_head;              /* the address in that word; the whole word of most arrays */
    int32_t off_shape_dda, off_chunk_stride;    /* the size of the blocks in a chunk of the nursery */
    int32_t rc_noted;                           /* from this count on a value may gain one in place: a nursery cell with fewer has to be noted */
    uint8_t fast_mask;
    int32_t off_arr_values, off_arr_count, off_arr_kind, off_arr_size, off_opaque;
    int32_t off_arr_store;                      /* where an array with holey_mask has the kind of its storage (JA_*); 0: all have values */
    int32_t off_home;
    int32_t off_ctx_array_shape, off_ctx_std;    /* the second: the byte that says that Array.prototype has no elements */
    uint8_t std_mask, holey_mask;
    uint32_t flag_dda;                          /* in the word at off_flags: an object that calls itself undefined */
    uint64_t typeof_str[TO_COUNT];              /* the strings typeof gives */
    uint64_t typeof_tag[16];                    /* the same by tag, 0 where the tag does not decide */
    const uint64_t *p_typeof_tag;               /* where compiled code finds that */
    int32_t off_func_props;                     /* where the properties of a function object are that has them inside */
    int32_t off_fn_bc, off_fn_varrefs, off_varref_pvalue, off_varref_value;
    int32_t off_ctx_exit;
    int32_t off_ctx_keep;           /* the engine's side of the shared routines, by JSK_* */
    int32_t off_ctx_counted, off_ctx_ptr, off_ctx_counter, off_ctx_tick, off_ctx_jitfp, off_ctx_exc, off_ctx_undef, off_ctx_false, off_ctx_more, off_ctx_osr;    /* the last: the interpreter frame code is entered with */
    /* a C function, and the frame the engine wants to find while it runs */
    int32_t off_cfn, off_cfn_magic, off_rt_classes, class_size, off_class_call, off_rt_frame, off_rt_cur, off_rt_forin_shape, off_rt_forin_key, off_rt_forin_idx,
            off_rt_forin_atom, off_rt_atoms, off_forin, off_forin_obj, off_forin_idx, off_forin_pin, off_mapit, off_mapit_kind, off_mapit_cur, off_rec_count,
            off_rec_empty, off_rec_map, off_rec_link, off_rec_next, off_rec_key, off_rec_value, off_map_records, off_shape_table, off_shape_prop, off_shape_mask, off_shape_count, off_shape_ysite,
            off_str_kind;
    int32_t frame_size, off_frame_prev, off_frame_func, off_frame_argv, off_frame_counts, off_frame_regs, off_frame_light, off_frame_rec;
    int32_t off_ctx_rt, off_rt_onechar;         /* the strings of one character below 256, where they were asked for before */
    int32_t off_rt_act, off_act_argc, off_act_argv;
    int32_t off_rt_look, off_rt_chain, off_shape_hash, off_shape_at;      /* the table of named reads by shape and name (js_look), what its entries hold for */
    int32_t off_run_fr, off_run_var_buf, off_run_arg_buf, off_run_argv, off_run_argc, off_run_ctl, off_run_nctl;
    int32_t ctl_size, off_ctl_kind, off_ctl_pc, ctl_iter;   /* a control entry of the frame; the kind of a for-of's */
    int32_t off_str_len, str_header, off_str_hash;
    uint32_t str_slice, str_other;              /* in the half word there: a slice; anything whose characters do not follow it */
    uint32_t flags_watched;                     /* the watched bit alone, if the room for fields fills the word above it; else 0 */
    uint32_t flags_event;                       /* mask in the 16-bit word at off_flags: prototype, watched */
    uint32_t flags_plain, flags_ext;            /* the same for CHECK_PLAIN: what is looked at, and what it has to be */
    uint32_t flags_arr;                         /* what it has to be for an array, which is exotic like all of them */
    int32_t off_bc_jitnat, off_bc_jitany, off_bc_nargs, off_bc_realm;
    int32_t off_shape_proto;
    uint16_t cls_proxy;
    uint16_t cls_forin, cls_mapit, cls_object, cls_array, cls_bytecode_fn, cls_c_fn, cls_ta_first, cls_ta_last, cls_dataview;
    uint8_t ta_kind[16];                        /* element kind per typed array class, from cls_ta_first */
    const void *step_out;                       /* where a helper leaves its second result and the ones after it */
    int (*regexp_keeps)(uint64_t bc);           /* what calls with a regexp of that bytecode leave in its lastIndex: 0 nothing, 1 only `test` and `exec`, 2 all */
    uint32_t iter_plain;                        /* walking an array runs nothing but the engine's own iterator */
    const void *fn_apply;                       /* the context's Function.prototype.apply, or NULL when it was replaced */
    const void *p_stack_limit, *p_zct_len, *p_zct_nobj, *p_zct_limit, *p_global_obj;
    int32_t off_rope_left, off_rope_depth;      /* of a rope of depth 0, which was made flat, the string on the left is all */
    const void *no_text;                        /* the empty string constants have */
    const void *ctx;
    /* the nursery, when this runtime has it: per class of plain objects where the next cell is, its size and the word in front of it */
    const void *y_cls;                          /* NULL: none */
    const void *y_site, *y_epoch;
    uint32_t y_region;                          /* what bits 30 and up of an address in the nursery are */
    uint32_t y_cls_size, y_site_size, off_y_bump, off_y_end, off_y_pre, off_y_made, off_y_pad;
    const uint16_t *objsite;                    /* the records of the places that make an empty object, by the number of the place */
    uint32_t nobjsite;
    uint32_t y_stride[JJ_NURSERY_CLASSES];      /* 0: the class was not used yet */
    uint64_t y_head[JJ_NURSERY_CLASSES], y_var_word;
    uint8_t plain_bsi[JJ_PLAIN_ROOM_MAX + 1];   /* the size class of the block of an object with this room */
    uint64_t y_arr_word;                        /* the same word of an array of up to 8 elements that is not longer than its room */
    int32_t off_arr_holes, off_arr_body;        /* and its count of holes; where its length and then its elements lie */
    uint64_t y_word;                            /* the flags, class and kind of a plain object, without its room and the epoch */
    int32_t y_room_shift, off_flagword, off_fields;
    uint64_t canon_nan;
#if QJS_EMBED
    const void *host_state;
    int32_t off_hs_ctx, off_hs_slot, off_ctx_host, off_host_data, off_tpl_depth, off_tpl_chain, off_big_len, off_big_tab;
    uint16_t cls_host, cls_host_data, cls_host_fn;
#endif
    uint8_t has_sse41;
    uint8_t slow_jumps;             /* a processor that decodes the 32 bytes around a jump at their end anew each time */
    uint8_t ta_frozen;                          /* a buffer that cannot be written exists: stores into typed arrays ask the engine */
} JJLayout;


/* What reading or storing a property does to an object of a shape, for sites that met too many shapes to name them: the property at `off`,
   or, with `to`, the shape the object has after the property was added there. */
#define JJ_TRANS_SHAPES     400
typedef struct JJTrans { int32_t from, to; uint32_t atom, off; uint8_t writable, used; } JJTrans;

/* A function object the code names. cells: for each variable it captures the address of its value and, if that is a function, the value; both
   0 for a variable of a frame that still runs. */
typedef struct JJFobj {
    const void *obj, *bc;
    const uint64_t *cells;
    uint32_t ncells;
    uint8_t used;
    uint8_t *cused;                 /* per variable: 1 its place, 2 its value; NULL with no variables */
    uint8_t *fixed;                 /* per variable: a const that has its value, which needs no check */
} JJFobj;

/* An object that a const holds, and its class, which an object keeps. */
typedef struct JJCobj {
    const void *obj;
    uint32_t cls;
} JJCobj;
#define JJ_MAX_FOBJS 256
#define JJ_MAX_COBJS 128

typedef struct JJInput {
    JJArena arena;
    const JJLayout *lay;
    void *ctx;
    int debug;                      /* a debugger listens: every call says where the variables are */
    JJFn fns[JJ_MAX_FNS];
    uint32_t nfns;
    JJShape *shapes;
    uint32_t nshapes, shapecap;
    JJTrans *trans;
    uint32_t ntrans;
    uint16_t *tfirst;               /* where those of a shape begin; NULL: there are none */
    int32_t this_shape;             /* what `this` has when the function is entered, if it is only used as a constructor of one class; -1 */
    uint32_t osr_pc;                /* where a live interpreter frame is taken over: a loop header or the function's start; or JJ_NO_OSR */
    const uint16_t *osr_types;      /* type sets of registers then variables, for a loop entry */
    const void *global_obj;
    const void *self_obj;           /* the only function object of the function, or NULL */
    JJCallee self_new;              /* the constructor of a derived class: what is known of its own instances. ishape -1: nothing */
    JJFobj *fobjs;                  /* by address */
    uint32_t nfobjs;
    JJCobj *cobjs;
    uint32_t ncobjs;
    int32_t array_shape;            /* a new array's; -1: unknown */
    int32_t regexp_shape;           /* a new regexp's; -1: unknown */
    int32_t ta_shape[16];           /* that of a typed array with nothing of its own, by class from cls_ta_first, whose length is what the engine
                                       says: the code is thrown away when that ends. -1: unknown */
    int32_t object_shape;           /* that of `{}`; -1: unknown */
    int32_t null_shape;             /* that of `{ __proto__: null }`, in the same way */
    int32_t asyncfn;                /* one more than the number in fns of the JS version of a call of an async function that never waits; 0: none */
    const void *asyncobj;           /* its function object */
    int32_t result_shape;           /* that of the { value, done } the engine makes; -1: unknown */
    struct JBWidenTab *widen;       /* loop variables that needed a wider form in an earlier try */
#if QJS_EMBED
    JJFast *fasts;                  /* room for JJ_MAX_FAST; NULL: there are none */
    uint32_t nfasts;
#endif
    int inline_total;               /* budget; cut when a first compile was too large */
    uint8_t count;                  /* 1: the code counts how often its blocks run; 2: that is known */
    double hot;                     /* with 2: how often a call has to run, for each byte of the function, to be worth its code */
    double copies;                  /* and at most so many times as often when the function runs from other places, too */
    double some;                    /* what runs less often calls routines where the instructions for it are many and the call is no great part of its cost */
    double small;                   /* with 2: what runs less often is made small */
    double few;                     /* and in what runs less often than this, long sequences are calls of routines that all code of the file shares */
    double seen, within;            /* how many of the instructions that ran are of this code; what an earlier compile of it found, or 0 */
    int inline_floor;               /* how far small functions, which are inlined without one, may go below it */
    uint32_t cancelled;             /* set by the engine's thread while the compile thread looks at it: see jit_cancel */
    int link;                       /* the code is for another process: addresses and atoms are read from a table the loader fills */
    int novec;                      /* the vectors did not fit into the registers */
    int verify, dump, exit_every;   /* debug builds */
    void *log;                      /* the FILE the graph is printed to; NULL: stderr */
} JJInput;

/* The compile gives up at its next look. Nothing else is passed along with it, so no order is needed. */
static inline void jit_cancel(JJInput *in) { __atomic_store_n(&in->cancelled, 1, __ATOMIC_RELAXED); }
static inline bool jit_cancelled(const JJInput *in) { return __atomic_load_n(&in->cancelled, __ATOMIC_RELAXED) != 0; }
#define JJ_NO_OSR 0xffffffffu

/* ---- graph ---- */
enum { R_NONE, R_TAG, R_I32, R_F64, R_BOOL, R_OBJ, R_PTR, R_VEC /* 16 bytes: four ints or two doubles */ };
#define R_WORD 9                    /* a property of 32 bits as it is in the object (JJ_NARROW); that of an object is its value, too */
#if QJS_WASM
#define R_F32 8                     /* only in the graphs of WebAssembly functions */
#define JJ_IS_FP(rep) ((rep) == R_F64 || (rep) == R_F32 || (rep) == R_VEC)
#else
#define JJ_IS_FP(rep) ((rep) == R_F64)
#endif
/* What is done to each lane of a vector. */
enum { VO_ADD, VO_SUB, VO_AND, VO_OR, VO_XOR, VO_MUL, VO_MIN, VO_MAX, VO_FADD, VO_FSUB, VO_FMUL, VO_FDIV,
       VO_FMIN, VO_FMAX,                                    /* the second one where the first is NaN */
       VO_FSQRT, VO_FNEG, VO_FABS, VO_FNEAR, VO_FFLOOR, VO_FCEIL, VO_FTRUNC /* of the first operand */ };
/* What a load or a store of a vector does on the way: how many elements of which kind there are in memory. In the register they are ints, or
   doubles where they are floats. SAT: a store of ints as bytes, the nearest one each. */
enum { VK_FULL, VK_U8X4, VK_S8X4, VK_U16X4, VK_S16X4, VK_SATX4, VK_U8X2, VK_S8X2, VK_U16X2, VK_S16X2, VK_SATX2, VK_I32X2, VK_F32X2 };

/* What a node reads or writes. */
enum {
    E_SHAPE = 1, E_SLOT = 2, E_ELEMS = 4, E_COUNT = 8, E_GLOBAL = 16, E_CELL = 32, E_ANY = 63, E_NCLASS = 6,
    E_KEEP = 64,        /* has an effect beside memory: never dropped */
};

/* Properties of an operation. */
enum {
    OF_PURE = 1,        /* equal nodes are one node */
    OF_CHECK = 2,       /* can leave the code */
    OF_CALL = 4,        /* an ordinary C call: registers C does not keep are lost */
    OF_JCALL = 8,       /* a call of JIT code: every register is lost */
    OF_COLD = 16,       /* has a helper call on a path seldom taken */
    OF_SITE = 32,       /* an observable call: publishes the frame */
    OF_TERM = 64,
    OF_POOL = 128,      /* in[0], in[1] name a range of the operand pool */
};

/* What only WebAssembly has (quickjs-wasm-lower.inc). Its graphs have no snapshots: what can trap is a node of its own. A 32-bit value has a
   clear upper half. Kinds in memory (JWM_*) are in the node's type. */
#if QJS_WASM
#define JJ_WASM_OPS(X) \
    X(WADDR, R_PTR, 0, 0, OF_PURE) /* an address in the instance; aux: offset */ \
    X(WIL, R_PTR, E_ANY, 0, 0) /* a field of the instance; aux: offset */ \
    X(WIS, R_NONE, 0, E_ANY | E_KEEP, 0) /* value */ \
    X(WPARG, R_PTR, 0, 0, 0) /* aux: number among the parameters on the stack */ \
    X(WLGET, R_PTR, E_ANY, 0, 0) /* a local in the frame; aux: its number */ \
    X(WLSET, R_NONE, 0, E_ANY | E_KEEP, 0) /* value */ \
    X(WLADDR, R_PTR, 0, 0, 0) /* its address */ \
    X(WLD, R_PTR, E_ANY, 0, 0) /* base, index or none; aux: offset */ \
    X(WST, R_NONE, 0, E_ANY | E_KEEP, 0) /* base, value, index or none */ \
    X(WFM, R_F64, E_ANY, 0, 0) /* in[0] op the number at in[1] + in[2] or none + aux; type: JWB_* */ \
    X(WIM, R_PTR, E_ANY, 0, 0) /* the same for integers; type: JA_*, 16 for 64 bits */ \
    X(WRM, R_NONE, E_ANY, E_ANY | E_KEEP, 0) /* number at in[0] + in[2] or none + aux: op in[1]; type: JA_*, 16 for 64 bits */ \
    X(WAT, R_I32, E_ANY, E_ANY | E_KEEP, 0) /* atomic: address or none, operand, what to put there instead of it; type: JWAT_*, log2 of the size << 4 */ \
    X(WFC, R_F64, 0, 0, OF_PURE) /* a constant in a register; aux: its number */ \
    X(WLEA, R_I32, 0, 0, OF_PURE) /* (in[0] << type) + in[1] or none + aux; type 16: 64 bits */ \
    X(WBOUND, R_NONE, 0, E_KEEP, 0) /* address or none: with aux added it is not above the size of the memory */ \
    X(WTRAPIF, R_NONE, 0, E_KEEP, 0) /* trap `aux` when the comparison holds; type: JCC_*, 16 for 64 bits */ \
    X(WISA, R_I32, 0, 0, OF_PURE) /* 1 if reference in[0] is of a type: aux: JW_ISA_*, type: the depth of the type, in[1] is its number, or its kind */ \
    X(WCAST, R_NONE, 0, E_KEEP, 0) /* the same: trap if not */ \
    X(WINIT, R_NONE, 0, E_ANY | E_KEEP, 0) /* reference in[1] into the new object in[0], where null is; aux: offset; type: JW_ISA_* of in[1] */ \
    X(WDIVO, R_NONE, 0, E_KEEP, 0) /* trap when the signed division does not fit; type 1: 64 bits */ \
    X(WCHKF, R_NONE, 0, E_KEEP, 0) /* trap unless the value fits an integer; aux 1: unsigned, 2: 64 bits */ \
    X(WTRAP, R_NONE, 0, E_KEEP, OF_TERM) \
    X(WDIV, R_I32, 0, 0, OF_PURE) /* aux: JWD_* */ \
    X(WUN, R_I32, 0, 0, OF_PURE) /* aux: JWU_* */ \
    X(WBI, R_I32, 0, 0, OF_PURE) /* aux: JWB_* */ \
    X(WVC, R_VEC, 0, 0, OF_PURE) /* a constant vector: the constant `aux` and the one behind it */ \
    X(WVOP, R_VEC, 0, 0, OF_PURE) /* aux: the opcode behind 0xfd, or JV_* | lane << 16. Shifts have a second operand that is an int */ \
    X(WPOLL, R_NONE, 0, E_KEEP, 0) \
    X(WTICK, R_I32, 0, E_KEEP, 0) /* one less than in[0]; at 0 the poll counter is charged, and it starts again */ \
    X(WCALL, R_PTR, E_ANY, E_ANY | E_KEEP, OF_CALL | OF_POOL) /* aux: index in wcalls */ \
    X(WTAIL, R_NONE, E_ANY, E_ANY | E_KEEP, OF_CALL | OF_POOL | OF_TERM) /* the same, and it returns for this function */ \
    X(WTABLE, R_NONE, 0, E_KEEP, OF_TERM) /* index below the number of targets, which is the type; aux: the first one in the pool */
#else
#define JJ_WASM_OPS(X)
#endif

/*  name, result, reads, writes, properties */
#define JJ_OPS(X) \
    X(NOP, R_NONE, 0, 0, 0) \
    X(CONST, R_TAG, 0, 0, OF_PURE) /* aux: constant */ \
    X(CONST_I32, R_I32, 0, 0, OF_PURE) \
    X(CONST_BOOL, R_BOOL, 0, 0, OF_PURE) \
    X(CONST_F64, R_F64, 0, 0, OF_PURE) /* aux: constant holding the bits */ \
    X(PARAM, R_TAG, 0, 0, OF_PURE) \
    X(THIS, R_TAG, 0, 0, OF_PURE) \
    X(CALLEE, R_OBJ, 0, 0, OF_PURE) \
    X(OSR, R_TAG, 0, E_KEEP, 0) /* aux: register, or JD_VAR | variable */ \
    X(OSRPTR, R_PTR, 0, 0, OF_PURE) /* aux: 0 the interpreter's frame, 1 its registers, 2 its variables */ \
    X(ACT_ARGC, R_I32, 0, 0, OF_PURE) /* the entry from C the code runs in, which is of the function compiled if that looks at it: what the call passed */ \
    X(ACT_ARGV, R_PTR, 0, 0, OF_PURE) /* and where that is */ \
    X(RUN_ARGC, R_I32, 0, 0, OF_PURE) /* the interpreter's frame: what the call passed */ \
    X(ARG_EL, R_TAG, E_CELL, 0, OF_PURE) /* that frame, a place among the arguments passed; aux: how many the function declares, or JN_NONE: in[0] is where they are */ \
    X(PHI, R_NONE, 0, 0, OF_POOL) \
    X(VOBJ, R_OBJ, 0, 0, 0) /* aux: virtual object; makes no code */ \
    X(JUMP, R_NONE, 0, E_KEEP, OF_TERM) \
    X(BRANCH, R_NONE, 0, E_KEEP, OF_TERM) \
    X(RETURN, R_NONE, 0, E_KEEP, OF_TERM) \
    X(EXIT, R_NONE, 0, E_KEEP, OF_TERM | OF_CHECK) \
    X(CHECK_OBJ, R_OBJ, 0, 0, OF_PURE | OF_CHECK) \
    X(CHECK_STR, R_TAG, 0, 0, OF_PURE | OF_CHECK) \
    X(CHECK_PRIM, R_TAG, 0, 0, OF_PURE | OF_CHECK) /* a number, string, bool, null or undefined: joined to a string with no program code run */ \
    X(CHECK_NUM, R_TAG, 0, 0, OF_PURE | OF_CHECK) /* a number, in either form */ \
    X(CHECK_TEXT, R_TAG, 0, 0, OF_PURE | OF_CHECK) /* a string, flat or a rope: enough for its length, which both have in the same place */ \
    X(CHECK_FLAT, R_TAG, 0, 0, OF_PURE | OF_CHECK | OF_COLD) /* a string: the flat form of a rope, which keeps it. aux 1: only of a short one or one that has it already */ \
    X(CHECK_NOTUNINIT, R_TAG, 0, 0, OF_PURE | OF_CHECK) /* aux 1: it fails only when the call before it did nothing, so it is never made to */ \
    X(UNBOX_I32, R_I32, 0, 0, OF_PURE | OF_CHECK) \
    X(UNBOX_F64, R_F64, 0, 0, OF_PURE | OF_CHECK | OF_COLD) \
    X(CHECK_SHAPE, R_NONE, E_SHAPE, 0, OF_PURE | OF_CHECK) \
    X(CHECK_SHAPES, R_NONE, E_SHAPE, 0, OF_PURE | OF_CHECK) /* aux: first << 4 | count in shape lists */ \
    X(CHECK_CLASS, R_NONE, 0, 0, OF_PURE | OF_CHECK) \
    X(CHECK_LENGTH, R_NONE, E_SHAPE, 0, OF_PURE | OF_CHECK) /* an array that has its length inside */ \
    X(CHECK_ARR, R_NONE, E_COUNT, 0, OF_PURE | OF_CHECK) /* aux 1: a guess about what never ran; from bit 1 the kind of its storage, 0: values */ \
    X(CHECK_PLAIN, R_NONE, E_COUNT, 0, OF_PURE | OF_CHECK) /* extensible, not exotic, nobody's prototype; only calls can change that. aux: with room for so many properties */ \
    X(CHECK_WORD, R_NONE, 0, 0, OF_PURE | OF_CHECK) /* the value fits in a property that is a word (JJ_NARROW) */ \
    X(WORD_VALUE, R_TAG, 0, 0, OF_PURE) /* the value of a word (R_WORD) */ \
    X(WORD_OF, R_TAG, 0, 0, OF_PURE | OF_CHECK) /* the word of an int or of any value (its rep becomes R_WORD); aux 1: of an int that is known to fit */ \
    X(CHECK_BC, R_NONE, 0, 0, OF_PURE | OF_CHECK) \
    X(CHECK_IS, R_NONE, 0, 0, OF_PURE | OF_CHECK) \
    X(CHECK_BOUNDS, R_NONE, 0, 0, OF_PURE | OF_CHECK) \
    X(CHECK_LE, R_NONE, 0, 0, OF_PURE | OF_CHECK) /* signed; aux 1: strictly less */ \
    X(CHECK_VAL, R_NONE, 0, 0, OF_PURE | OF_CHECK) /* the 64 bits; aux: constant */ \
    X(BOX, R_TAG, 0, 0, OF_PURE | OF_COLD) \
    X(I32_TO_F64, R_F64, 0, 0, OF_PURE) \
    X(U32_TO_F64, R_F64, 0, 0, OF_PURE) \
    X(F64_TO_I32, R_I32, 0, 0, OF_PURE | OF_CHECK) \
    X(F64_WRAP, R_I32, 0, 0, OF_PURE | OF_COLD) \
    X(TO_BITS, R_I32, 0, 0, OF_PURE | OF_CHECK | OF_COLD) /* ToInt32 of a number, undefined, null or a boolean */ \
    X(TO_NUM, R_F64, 0, 0, OF_PURE | OF_CHECK | OF_COLD) /* ToNumber of a number, undefined, null or a boolean; aux: null gives NaN as well */ \
    X(BOOL_TO_I32, R_I32, 0, 0, OF_PURE) \
    X(IADD, R_I32, 0, 0, OF_PURE | OF_CHECK) \
    X(ISUB, R_I32, 0, 0, OF_PURE | OF_CHECK) \
    X(IMUL, R_I32, 0, 0, OF_PURE | OF_CHECK) \
    X(IDIV, R_I32, 0, 0, OF_PURE | OF_CHECK) \
    X(IMOD, R_I32, 0, 0, OF_PURE | OF_CHECK) \
    X(ITDIV, R_I32, 0, 0, OF_PURE) /* by the constant aux >= 2, cut off */ \
    X(INEG, R_I32, 0, 0, OF_PURE | OF_CHECK) \
    X(IADDW, R_I32, 0, 0, OF_PURE) \
    X(ISUBW, R_I32, 0, 0, OF_PURE) \
    X(IMULW, R_I32, 0, 0, OF_PURE) \
    X(IAND, R_I32, 0, 0, OF_PURE) \
    X(IOR, R_I32, 0, 0, OF_PURE) \
    X(IXOR, R_I32, 0, 0, OF_PURE) \
    X(ISHL, R_I32, 0, 0, OF_PURE) \
    X(ISAR, R_I32, 0, 0, OF_PURE) \
    X(ISHR, R_I32, 0, 0, OF_PURE) \
    X(IROR, R_I32, 0, 0, OF_PURE) /* to the right by aux */ \
    X(CLZ, R_I32, 0, 0, OF_PURE) /* the zero bits at the top */ \
    X(CHECK_NONNEG, R_I32, 0, 0, OF_PURE | OF_CHECK) \
    X(ICMP, R_BOOL, 0, 0, OF_PURE) /* aux: JCC_* */ \
    X(FCMP, R_BOOL, 0, 0, OF_PURE) \
    X(VCMP, R_BOOL, 0, 0, OF_PURE) /* the 64 bits, eq or ne */ \
    X(TAGCMP, R_BOOL, 0, 0, OF_PURE) /* aux: tag | invert << 8 */ \
    X(NULLISH, R_BOOL, 0, 0, OF_PURE) /* aux: invert */ \
    X(BNOT, R_BOOL, 0, 0, OF_PURE) \
    X(TRUTHY, R_BOOL, 0, 0, OF_PURE | OF_COLD) \
    X(SHAPE_IS, R_BOOL, E_SHAPE, 0, OF_PURE) \
    X(WORD_FITS, R_BOOL, 0, 0, OF_PURE) /* CHECK_WORD as a truth value */ \
    X(BC_IS, R_BOOL, 0, 0, OF_PURE) /* a function object with this bytecode */ \
    X(SEQ, R_BOOL, 0, 0, OF_PURE | OF_COLD) /* strict equality of any two values; aux: invert */ \
    X(NAME, R_PTR, 0, 0, OF_PURE | OF_COLD) /* a value that is only compared with names known now: the one string of its text that names of properties\
       have, or something that is none of those; not counted */ \
    X(HOME, R_TAG, 0, 0, OF_PURE) /* function: the object its `super` starts from, or undefined; it gets that when it is made */ \
    X(ACCESSOR, R_OBJ, E_SLOT, 0, OF_PURE | OF_CHECK) /* property array, object: the getter of the accessor at offset aux & ~1, or its setter (aux & 1); none leaves the code */ \
    X(PROTO, R_OBJ, E_SHAPE, 0, OF_PURE | OF_CHECK) /* object: its prototype; one without leaves the code */ \
    X(INSTOF, R_BOOL, E_SHAPE, 0, OF_PURE | OF_CHECK | OF_COLD) /* value, object: is it among the value's prototypes? A proxy leaves the code */ \
    X(TYPEOF, R_TAG, 0, 0, OF_PURE | OF_COLD) \
    X(TYPEOF_IS, R_BOOL, 0, 0, OF_PURE | OF_COLD) /* aux: TO_* | invert << 8 */ \
    X(ICLAMP8, R_I32, 0, 0, OF_PURE) \
    X(FADD, R_F64, 0, 0, OF_PURE) \
    X(FSUB, R_F64, 0, 0, OF_PURE) \
    X(FMUL, R_F64, 0, 0, OF_PURE) \
    X(FDIV, R_F64, 0, 0, OF_PURE) \
    X(FNEG, R_F64, 0, 0, OF_PURE) \
    X(FABS, R_F64, 0, 0, OF_PURE) \
    X(FSQRT, R_F64, 0, 0, OF_PURE) \
    X(FMINMAX, R_F64, 0, 0, OF_PURE) /* aux: 1 the larger one; -0 is below 0, and NaN goes on */ \
    X(FROUND, R_F64, 0, 0, OF_PURE) /* aux: 0 nearest even, 1 floor, 2 ceil, 3 trunc */ \
    X(FCALL, R_F64, 0, 0, OF_PURE | OF_CALL) /* aux: helper taking one or two doubles */ \
    X(FCALLP, R_F64, 0, 0, OF_PURE | OF_CALL) /* aux: constant, the address of a pointer to a double function */ \
    X(LOAD_PROPS, R_PTR, E_SHAPE, 0, OF_PURE) \
    X(LOAD_SLOT, R_TAG, E_SLOT, 0, OF_PURE) \
    X(LOAD_ELEMS, R_PTR, E_COUNT, 0, OF_PURE) \
    X(LOAD_COUNT, R_I32, E_COUNT, 0, OF_PURE) \
    X(LOAD_OPAQUE, R_PTR, E_ELEMS, 0, OF_PURE | OF_CHECK) /* the C structure behind an object of an embedder's class; none leaves the code */ \
    X(LOAD_ROOM, R_I32, E_COUNT, 0, OF_PURE) /* how many more elements an array of values has room for, 0 for one with holes or another storage */ \
    X(LOAD_STORE_KIND, R_I32, E_SHAPE, 0, OF_PURE) /* of an array: the kind of its storage, 0 for values and for most other objects. Only what runs in the engine changes it: the stores and appends here never do */ \
    X(LOAD_CLASS, R_I32, 0, 0, OF_PURE) /* the object's class, which never changes */ \
    X(LOAD_ELEM, R_TAG, E_ELEMS, 0, OF_PURE | OF_CHECK) /* a hole leaves the code */ \
    X(LOAD_TA, R_I32, E_ELEMS, 0, OF_PURE) /* aux: TA_*; float kinds give R_F64 */ \
    X(DV_LD, R_I32, E_ELEMS, 0, 0) /* bytes, offset, the view; aux: TA_* | swap the bytes << 8; float kinds give R_F64. Behind its checks */ \
    X(DV_ST, R_NONE, 0, E_ELEMS | E_KEEP, 0) /* bytes, offset, value; aux as above */ \
    X(DV_SWAP, R_I32, 0, 0, OF_PURE) /* the int as it is stored in the other order of bytes; aux: TA_* */ \
    X(STORE_TA, R_NONE, 0, E_ELEMS | E_KEEP, 0) \
    X(STORE_NUM, R_NONE, 0, E_ELEMS | E_KEEP, 0) /* elements, index, value: a number over a number; aux 1: an int over an int, whose tag stays */ \
    X(STORE_SLOT, R_NONE, 0, E_SLOT | E_KEEP, OF_COLD) /* object, value; aux: offset */ \
    X(STORE_ELEM, R_NONE, 0, E_ELEMS | E_KEEP, OF_COLD | OF_CHECK) /* object, index, value */ \
    X(SLOT_OR, R_TAG, E_SHAPE | E_SLOT | E_COUNT | E_GLOBAL, 0, OF_PURE | OF_CHECK | OF_COLD) /* object, name, offset: the property's value for the shapes in the list `aux` (as CHECK_SHAPES), for others what a lookup finds */ \
    X(LEQ, R_BOOL, 0, 0, OF_PURE | OF_CHECK | OF_COLD) /* == of two values, as long as it runs no code; aux: invert */ \
    X(ELEM_OR, R_TAG, E_SHAPE | E_COUNT | E_ELEMS, 0, OF_PURE | OF_CHECK | OF_COLD) /* array, index: the element, or undefined when there is none; aux 1: whether there is one */ \
    X(CHECK_END, R_NONE, E_SHAPE | E_SLOT | E_COUNT, 0, OF_PURE | OF_CHECK) /* a plain array that ends with its last element; without holes, unless aux */ \
    X(GROW, R_NONE, 0, E_SLOT | E_ELEMS | E_COUNT | E_KEEP, OF_COLD | OF_CHECK) /* array, index: there is an element, a new last one if need be. aux: how; from bit 2 the kind of its storage, then only its end, and the element is not written */ \
    X(SHRINK, R_NONE, 0, E_SLOT | E_COUNT | E_KEEP, 0) /* array: without its last element, which holds nothing any more */ \
    X(CELL_PTR, R_PTR, E_COUNT, 0, OF_PURE) /* where the closure's variable `aux` lives; that only changes when its frame ends, in a call */ \
    X(LOAD_ABS, R_TAG, E_GLOBAL, 0, OF_PURE) /* aux: constant holding an address */ \
    X(STORE_ABS, R_NONE, 0, E_GLOBAL | E_KEEP, OF_COLD) /* value; aux: constant holding an address */ \
    X(STR_LEN, R_I32, 0, 0, OF_PURE) \
    X(CHARCODE, R_I32, 0, 0, OF_PURE) /* flat string, index in range, and STR_DATA of the string where that was moved out of a loop */ \
    X(STR_DATA, R_PTR, 0, 0, OF_PURE) /* where the characters of a flat string are, with all bits inverted when they have 16 bits */ \
    X(LOAD_VAR, R_TAG, E_CELL, 0, OF_PURE) /* a variable at a CELL_PTR or in the interpreter's frame; aux: offset */ \
    X(STORE_VAR, R_NONE, 0, E_CELL | E_KEEP, OF_COLD) /* variables, value; aux: offset */ \
    /* a load and the check of its value in one, made late; the result says which: an int, a double or an object. Operands as above */ \
    X(TLOAD_SLOT, R_I32, E_SLOT, 0, OF_PURE | OF_CHECK | OF_COLD) \
    X(TLOAD_ELEM, R_I32, E_ELEMS, 0, OF_PURE | OF_CHECK | OF_COLD) \
    X(TLOAD_VAR, R_I32, E_CELL, 0, OF_PURE | OF_CHECK | OF_COLD) \
    X(TLOAD_ABS, R_I32, E_GLOBAL, 0, OF_PURE | OF_CHECK | OF_COLD) \
    X(FR_LD, R_TAG, 0, 0, 0) /* a register of the interpreter's frame, right after the instruction that wrote it */ \
    X(FR_ST, R_NONE, 0, E_CELL | E_KEEP, 0) /* registers, value; a register borrows, so nothing is counted. LOAD_VAR reads them, too */ \
    X(ITER, R_TAG, E_ANY, E_ANY | E_KEEP, OF_COLD | OF_SITE) /* frame, registers; aux: window. The next value, or UNINIT at the end */ \
    X(UNHOLE, R_TAG, 0, 0, OF_PURE) /* undefined in place of UNINIT */ \
    /* plain machine operations, for code that is not JS (quickjs-jit-core.h) */ \
    X(LPARAM, R_PTR, 0, 0, 0) /* aux: number among the parameters of its class */ \
    X(LRET, R_NONE, 0, E_KEEP, OF_TERM) \
    X(LBIN, R_PTR, 0, 0, OF_PURE) /* aux: JA_*, 64 bits */ \
    X(LCMP, R_BOOL, 0, 0, OF_PURE) /* aux: JCC_* */ \
    X(LEXT, R_PTR, 0, 0, OF_PURE) /* aux: 0 zero, 1 sign extension of 32 bits; to R_I32: the lower half */ \
    X(LLD, R_PTR, E_ANY, 0, 0) /* base, index; aux: (JM_* | shift of the index << 5) << 24 | offset */ \
    X(LST, R_NONE, 0, E_ANY | E_KEEP, 0) /* base, value, index */ \
    X(LSEL, R_PTR, 0, 0, OF_PURE) /* condition, value if true, value if false */ \
    X(VLD, R_VEC, E_ANY, 0, 0) /* as LLD; the kind is one of VK_* */ \
    X(VST, R_NONE, 0, E_ANY | E_KEEP, 0) /* as LST */ \
    X(VBIN, R_VEC, 0, 0, OF_PURE) /* aux: VO_* */ \
    X(VSHIFT, R_VEC, 0, 0, OF_PURE) /* aux: JA_* << 8 | how far */ \
    X(VSPLAT, R_VEC, 0, 0, OF_PURE) /* an int or a double in every lane */ \
    X(VCVT, R_VEC, 0, 0, OF_PURE) /* the two ints in the lower half to doubles; aux 1: two doubles to ints, cut off */ \
    X(VBAD, R_I32, 0, 0, OF_PURE) /* not 0 when one of the two doubles may not become an int that way */ \
    X(VRED, R_I32, 0, 0, OF_PURE) /* aux: VO_*: the four ints of a vector put together */ \
    X(LCALL, R_PTR, E_ANY, E_ANY | E_KEEP, OF_CALL | OF_POOL) /* aux: symbol */ \
    X(CALL_H, R_TAG, E_ANY, E_ANY | E_KEEP, OF_CALL | OF_SITE | OF_POOL) /* aux: helper */ \
    X(CALL_S, R_TAG, E_ANY, E_SHAPE | E_SLOT | E_KEEP, OF_CALL | OF_SITE | OF_POOL) /* a helper that only stores a property */ \
    X(CALL_P, R_TAG, E_ANY, 0, OF_CALL | OF_SITE | OF_POOL) /* a helper that changes nothing JS can see */ \
    X(CALL_V, R_TAG, E_ANY, E_CELL | E_KEEP, OF_CALL | OF_SITE | OF_POOL) /* a helper that only stores to a variable */ \
    X(CALL_N, R_TAG, E_ANY, E_ANY | E_KEEP, OF_CALL | OF_SITE | OF_POOL) /* aux: NK_*, from bit 8 the arguments given, from bit 16 the class; callee, this, the arguments and `undefined` for those missing */ \
    X(CALL_F, R_TAG, E_ANY, E_ELEMS | E_KEEP, OF_CALL | OF_POOL) /* as CALL_N with NK_FAST, for values known to have the types of the entry; numbers and booleans are not wrapped. It runs no JS, so it changes bytes of buffers at most */ \
    X(CALL_W, R_TAG, E_ANY, E_ANY | E_KEEP, OF_CALL | OF_SITE | OF_POOL) /* helper(ctx, in0, in1, window, count) */ \
    X(CALL_A, R_OBJ, 0, E_KEEP, OF_CALL | OF_SITE | OF_POOL) /* the same for an allocation */ \
    X(CALL_D, R_TAG, E_ANY, E_ANY | E_KEEP, OF_JCALL | OF_SITE | OF_POOL) /* the same as CALL_W with JH_CALL, but a function with code is entered from here */ \
    X(CALL_JIT, R_TAG, E_ANY, E_ANY | E_KEEP, OF_JCALL | OF_SITE | OF_POOL) /* aux: bytecode; callee, this, arguments */ \
    X(RELOAD, R_NONE, 0, 0, 0) /* a register for a value that lives in memory, for the uses that follow */ \
    X(PATCH, R_NONE, 0, E_KEEP, OF_CHECK) /* no code; invalidation writes a jump to its exit here */ \
    X(COUNT, R_NONE, 0, E_KEEP, 0) /* address of a number, which grows by one */ \
    X(POLL, R_NONE, 0, E_KEEP, OF_COLD | OF_SITE | OF_CHECK) \
    JJ_WASM_OPS(X)

enum {
#define X(n, r, rd, wr, f) J_##n,
    JJ_OPS(X)
#undef X
    J_NOPS
};

typedef struct JJOpInfo {
    const char *name;
    uint8_t rep, rd, wr;
    uint16_t flags;
} JJOpInfo;
extern const JJOpInfo jj_ops[J_NOPS];

enum { JCC_EQ, JCC_NE, JCC_LT, JCC_LE, JCC_GT, JCC_GE, JCC_B, JCC_BE, JCC_A, JCC_AE, JCC_O, JCC_NO, JCC_S,
       JCC_NLT, JCC_NLE, JCC_NGT, JCC_NGE };  /* the last four: negated double compares, true for NaN */

enum { NF_CHECK = 1, NF_HOISTED = 2, NF_USED = 4, NF_NONNEG = 8, NF_KNOWN = 16, NF_THROWS = 32, NF_TRUNC = 64, NF_EXACT = 128 };
/* KNOWN: the check always holds. TRUNC: only the low 32 bits of the sum matter. */

#define JN_NONE 0xffffffffu

typedef struct JNode {
    uint16_t op;
    uint8_t rep, flags;
    uint16_t type;
    uint16_t block;
    uint32_t in[3];
    uint32_t aux;
    uint32_t next;
    uint32_t snap;
} JNode;
_Static_assert(sizeof(JNode) == 32, "a node is 32 bytes");

typedef struct JBlock {
    uint32_t first, last;
    uint32_t succ[2];               /* taken, not taken; JN_NONE */
    uint32_t pred[2];               /* only what phis need; more predecessors are in the pool */
    uint32_t preds, npreds;         /* range in the operand pool */
    uint32_t idom;
    uint16_t loop;                  /* innermost loop + 1, or 0 */
    uint16_t depth;
    uint8_t cold, sealed;
    uint8_t small;                  /* by the recorded counts, 3: so seldom run that what takes little room is better than what is fast; 2: long sequences are calls
                                       of routines; 1: those which allocate or call */
    uint32_t ver[E_NCLASS];         /* memory versions at its end */
} JBlock;

typedef struct JLoop {
    uint32_t header, preheader, latch;
    uint32_t first_blk, last_blk;   /* positions in the block order */
    uint32_t parent;                /* loop + 1, or 0 */
    uint32_t snap;                  /* the state before the loop, for moved checks */
    uint8_t writes, nohoist, has_call, noindex;     /* noindex: only the counter's own checks may be moved */
} JLoop;

/* Destinations of a snapshot entry. */
#define JD_REG 0x0000
#define JD_VAR 0x4000
#define JD_ARG 0x8000
#define JD_MORE 0xc000              /* one of the four below, which only the frame of an inlined function has */
#define JD_CELLV 0xc000             /* the cell of a captured variable, */
#define JD_CELLA 0xd000             /* and of a captured argument */
#define JD_CTL 0xe000               /* entry `n` of its control stack: JD_CTL | n * 4 | which */
#define JD_NT 0xf000                /* its new.target, when that is not the function itself */
#define JD_KIND(d) ((d) & 0xc000)
#define JD_KIND2(d) ((d) & 0xf000)
#define JD_IDX(d)  ((d) & 0x3fff)
#define JD_IDX2(d) ((d) & 0x0fff)
enum { JDC_ITER, JDC_NEXT, JDC_INDEX, JDC_WHAT };       /* the last: JJ_CTL(kind, register, address) */
enum { JCK_CATCH, JCK_GOSUB, JCK_ITER };
#define JJ_CTL(kind, reg, pc) ((int32_t)((pc) | (uint32_t)(kind) << 16 | (uint32_t)(reg) << 18))     /* a register is below JD_VAR */
#define JJ_CTL_PC(v)   ((uint32_t)(v) & 0xffff)
#define JJ_CTL_KIND(v) ((int)((uint32_t)(v) >> 16 & 3))
#define JJ_CTL_REG(v)  ((int)((uint32_t)(v) >> 18))

typedef struct JSnapEnt { uint32_t dst, node; } JSnapEnt;
typedef struct JSnapV { uint32_t node, shape, first, n; } JSnapV;      /* a virtual object and its fields (in the pool) */

enum { JSF_CTOR = 1,                /* the level was entered by `new`: `this` is the result unless an object is returned */
       JSF_SHOWN = 2 };             /* a snapshot of a call that is only there to be looked at: no handler is open in it */

typedef struct JSnap {
    uint32_t parent;                /* the caller's snapshot, or JN_NONE */
    uint32_t fn;                    /* index in fns */
    uint32_t pc;                    /* where the interpreter goes on */
    uint32_t cur_pc;                /* the instruction the frame is at, for a backtrace */
    uint32_t first, n;              /* entries */
    uint32_t vfirst, nv;            /* virtual objects */
    uint32_t callee, thisv;         /* nodes */
    uint16_t argc, dst;             /* arguments passed; the caller's register for the result (byte offset) */
    uint32_t flags;
} JSnap;

enum { JX_TYPE, JX_SHAPE, JX_BOUNDS, JX_OVERFLOW, JX_TARGET, JX_COLD, JX_HOIST, JX_INVALID, JX_POLL, JX_LEAVE, JX_LOOP, JX_LOOP2, JX_HOIST2, JX_SELF, JX_WIDE, JX_NREASONS,
       JX_CATCH = 200 };            /* not an exit: a call whose state a handler of the function needs */

/* A growing array in the arena. */
#define JJ_VEC(T) struct { T *v; uint32_t n, cap; }
int jj_grow(JJArena *a, void *vec, size_t elem, uint32_t need);
#define jj_push(a, vec, ...) \
    ((vec)->n < (vec)->cap || jj_grow(a, vec, sizeof((vec)->v[0]), (vec)->n + 1) ? ((vec)->v[(vec)->n++] = (__VA_ARGS__), 1) : 0)

#if QJS_WASM
enum { JWAT_LOAD, JWAT_STORE, JWAT_ADD, JWAT_SUB, JWAT_AND, JWAT_OR, JWAT_XOR, JWAT_XCHG, JWAT_CMPXCHG, JWAT_FENCE };      /* atomic operations: the groups of JWA_*, and JWA_FENCE */
/* Kinds in memory: how wide, and how the rest of the register is filled: with the sign up to 32 bits (S), or to all 64 (L). */
enum { JWM_8U, JWM_8S, JWM_8L, JWM_16U, JWM_16S, JWM_16L, JWM_32, JWM_32L, JWM_64, JWM_F32, JWM_F64, JWM_V128, JWM_FIXED = 0x100 /* nobody changes it */, JWM_TRAPS = 0x200 /* it may be outside the memory */, JWM_CROSS = 0x1000 /* a store of
       arm64 that may cross its end */ };
#define JWM_SCALE(t) ((t) >> 10 & 3)    /* the index is shifted left by this; also of the operations that read or write memory themselves */
/* JWD_REM without JWD_U is the signed remainder, and so on. */
enum { JWD_U = 1, JWD_REM = 2, JWD_64 = 4 };
/* On one value. After F2I, SAT and I2F follow in this order: signed 32, unsigned 32, signed 64, unsigned 64 bits. */
enum {
    JWU_CLZ, JWU_CTZ, JWU_POPCNT, JWU_SX8, JWU_SX16, JWU_ABS, JWU_NEG, JWU_NEAREST, JWU_FLOOR, JWU_CEIL, JWU_TRUNC, JWU_SQRT,
    JWU_FCVT /* between the two float types */, JWU_BITS /* between a float and the integer of its size */,
    JWU_F2I /* known to fit */, JWU_SAT = JWU_F2I + 4, JWU_I2F = JWU_SAT + 4,
};
enum { JWB_ADD, JWB_SUB, JWB_MUL, JWB_DIV, JWB_MIN, JWB_MAX, JWB_COPYSIGN, JWB_ROTL, JWB_ROTR };
/* Vector operations a processor has and WebAssembly does not. SWIZZLE: an index with its highest bit set gives 0, others above 15 anything. */
enum {
    JV_SWIZZLE = 0x100, JV_LAST = 0x113 /* the last one of WebAssembly */,
    JV_HIGH /* the upper half in the lower one */, JV_MADDUBS, JV_MULHRS, JV_MULU32, JV_MULS32 /* of the lower halves of 64-bit lanes */,
    JV_CVT32, JV_CVT64 /* to int, towards zero; 1 << 31 for what does not fit */, JV_HADD16, JV_HADD32 /* sums of neighbours */,
    JV_UNORD32, JV_UNORD64 /* one of the two is a NaN */, JV_SUM16, JV_SUM32 /* of all lanes */, JV_COUNT
};
/* Who is called: a function of the module, straight or through its JWFunc; an imported one; the JWFunc that is the first operand; the same, or a
   JWPair, when it is known to be a function of the module; a helper. */
enum { JWC_DIRECT, JWC_SLOT, JWC_IMPORT, JWC_REF, JWC_LOCAL, JWC_HELPER, JWC_TRY /* nobody, and no code: the branch behind it has its `pad`, and goes to
   its second block when a call with the same one throws */ };
typedef struct JWCallN { uint8_t kind; uint32_t target, nstack, pad; } JWCallN;     /* nstack: words of arguments in memory; pad: number of the JWC_TRY that gets what it throws, or 0 */
#endif

#if QJS_WASM
/* An instruction: the byte in the module, and the place, plus one, of the call whose function was put in there; 0: it is the function's own. */
typedef struct JWPlace { uint32_t at, up; } JWPlace;
#endif
typedef struct JGraph {
    JJInput *in;
    JJArena *a;
    const JJLayout *lay;
    JJ_VEC(JNode) n;
    JJ_VEC(JBlock) b;
    JJ_VEC(uint32_t) order;         /* blocks in emission order */
    JJ_VEC(uint32_t) pool;
    JJ_VEC(JLoop) loops;
    JJ_VEC(JSnap) snaps;
    JJ_VEC(JSnapEnt) ents;
    JJ_VEC(JSnapV) vsnaps;
    JJ_VEC(uint64_t) consts;
    JJ_VEC(uint32_t) shlist;        /* shape lists of CHECK_SHAPES */
    uint8_t *reason;                /* exit reason per node; JJ_MAX_NODES */
    uint32_t *blame;                /* fn << 16 | pc per node: where a failed check leaves feedback */
    uint32_t *uses;                 /* per node, counted by the passes */
    uint32_t nuses;                 /* how many of them there is room for */
    uint32_t nvec;                  /* loops that got one with vectors in front */
    uint32_t nsplit;                /* loops that became one per case */
    uint32_t put_epoch_used, iter_used, ta_put_used;
    uint32_t feats;                 /* GF_*: what the graph contains, so that a pass with nothing to do is not run */
    int cabi;                       /* an ordinary C function: no JS frame, no exits */
#if QJS_WASM
    int wasm;                       /* a WebAssembly function; `cabi` is set as well */
    int wcatches;                   /* control may come back to it from calls that did not return */
    int wleaves, wcallsany;         /* it calls through a JWFunc of maybe another instance; it calls anything of WebAssembly */
    uint32_t wargs;                 /* words of the parameters on the stack, which the function takes off when it returns: even */
    uint32_t wlocals;               /* locals in the frame */
    uint32_t max_nodes;
    JJ_VEC(JWCallN) wcalls;
    int notes;                      /* where the code of each instruction is gets noted, for a backtrace: */
    JJ_VEC(JWPlace) places;
    JJ_VEC(uint32_t) placeof;       /* per node: its place, plus one. The passes' own nodes have none */
#endif
    int failed;
    const char *why;
} JGraph;

static inline JNode *jj_at(JGraph *g, uint32_t i) { return &g->n.v[i]; }
static inline int jj_ninputs(const JNode *n)
{
    if (jj_ops[n->op].flags & OF_POOL)
        return (int)n->in[1];
    return n->in[0] == JN_NONE ? 0 : n->in[1] == JN_NONE ? 1 : n->in[2] == JN_NONE ? 2 : 3;
}
static inline uint32_t *jj_inputs(JGraph *g, JNode *n)
{
    return (jj_ops[n->op].flags & OF_POOL) && n->in[1] != 0 ? &g->pool.v[n->in[0]] : n->in;
}

/* A block is made after the one that dominates it. */
static inline int jj_dominates(JGraph *g, uint32_t a, uint32_t b)
{
    while (b != JN_NONE && b > a)
        b = g->b.v[b].idom;
    return a == b;
}

enum { GF_SUM = 1, GF_BITOP = 2, GF_CALL = 4, GF_MUL = 8, GF_JOIN = 16, GF_WRAP = 32, GF_ROT = 64, GF_SEQ = 128, GF_CHAR = 256 };

/* ---- allocation result ---- */
#define JJ_NOREG 0xff
#define JJ_ARG_SLOT(i) (-2 - (int32_t)(i))
#define JJ_SLOT_CALLEE 0            /* the first two slots hold what the function was entered with */
#define JJ_SLOT_THIS   1
typedef struct JLoc {
    uint8_t reg;                    /* number in its class, or JJ_NOREG */
    uint8_t fp;
    uint8_t slot_live;              /* the slot is written after the definition */
    uint8_t in_slot;                /* a handler reads it, so it needs a slot whatever register it has */
    int32_t slot;                   /* spill slot; -1: none; below: an argument's place in the caller's frame, JJ_ARG_SLOT */
    uint32_t start, end;            /* positions */
} JLoc;

#if QJS_WASM
/* A register that is stored in front of a call and loaded behind it; the first of a node's is at JAlloc.around_at, minus one, the last has `end`.
   Of a division on x86-64: `slot` is the set of registers to put back. */
typedef struct JAround { uint8_t reg, fp, vec, store, load, end; int32_t slot; } JAround;
#endif

typedef struct JAlloc {
    JLoc *loc;                      /* per node */
    uint32_t *pos;                  /* position per node */
    uint32_t nslots;
    uint32_t out_words;             /* words of the outgoing argument area */
    JJ_VEC(uint32_t) live;          /* node numbers with an interval, sorted by start */
    uint32_t *block_pos;            /* first position of each block */
    uint8_t any_cold;
#if QJS_WASM
    JJ_VEC(JAround) around;
    uint32_t *around_at;
#endif
} JAlloc;

/* ---- output ---- */
enum { JRL_HELPER, JRL_CALL };      /* x64: rel32 of a call; arm64: bl */
/* The stubs that leave the code, one for each exit. arm64: a call, and they are behind one another at `exits_at`. x86-64: one byte that pushes a register and falls
   into the next one; behind the last of a group is a call, and behind that in two bytes the number that follows the last exit's. The group is where a short jump
   reaches it, if there is such a place. How much was pushed says which of its stubs it was. */
#define JJ_EXIT_BYTES (JJ_X64 ? 1 : 4)
#define JJ_EXIT_GROUP 64
#define JRL_TAIL (1u << 31)          /* of `helper`: a jump, not a call */
#define JRL_SYMBOL 1024              /* helper numbers from here on are symbols of a core module */
typedef struct JReloc { uint32_t pos; uint32_t helper; } JReloc;
/* An atom among the operands of a helper is marked, so that code for another process can tell it from a number. */
#define JJ_ATOM(a) ((uint64_t)1 << 62 | (uint32_t)(a))
#define NF_BITS 0x40                /* of J_ICMP, J_LCMP in WebAssembly code: `in[0] & in[1]` is compared with 0 */
#define JJ_SEL_FUSED 1              /* aux of a select: the comparison before it is only made to set the flags */
#define JJ_IS_ATOM(v) ((uint64_t)(v) >> 62 == 1)
/* The same for a number that may need more than 32 bits, which without the mark is an address. */
#define JJ_NUM(v) ((uint64_t)1 << 63 | (uint64_t)(v))
#define JJ_IS_NUM(v) ((uint64_t)(v) >> 62 == 2)
/* An entry of the table the loader fills: the engine address, value or atom that belongs there; the address of the place where the nursery
   counts objects of a shape, whose number is wanted; the address of a helper. The first two entries of a JS function's table: its JSJitCode,
   and a word that is not 0 once the code must not go on. */
enum { JLK_VALUE, JLK_ATOM, JLK_RAW, JLK_SITE, JLK_HELPER, JLK_SELF, JLK_DEAD, JLK_DATA /* a regexp's own */ };
#define JJ_LINK_SELF 0
#define JJ_LINK_DEAD 1
typedef struct JLink { uint64_t v; uint32_t kind; } JLink;

/* Where a value is when code is left. */
enum { JL_CONST, JL_GPR, JL_FPR, JL_SLOT, JL_VOBJ, JL_PARAM, JL_THIS, JL_CALLEE };
#define JLOC(kind, rep, idx) ((uint32_t)(kind) << 28 | (uint32_t)(rep) << 24 | (uint32_t)(idx))
#define JLOC_KIND(l) ((l) >> 28)
#define JLOC_REP(l)  (((l) >> 24) & 15)
#define JLOC_IDX(l)  ((l) & 0xffffff)

typedef struct JSJitExit {
    uint32_t snap;                  /* index of the encoded snapshot */
    uint32_t blame;                 /* function << 16 | bytecode address */
    uint16_t count;
    uint8_t reason, flags;
} JSJitExit;

typedef struct JSJitSite {
    uint32_t snap;                  /* the state at the call, for a handler of the function; JN_NONE: nobody catches here */
    uint32_t bt;                    /* snapshot that names the position */
    uint32_t map, nmap;             /* range of slot numbers in maps */
} JSJitSite;

typedef struct JSJitPatch { uint32_t at, stub; } JSJitPatch;

/* A snapshot in the output: one level; `parent` names the caller's. */
typedef struct JSJitSnap {
    uint32_t parent, fn, pc, cur_pc;
    uint32_t first, n, vfirst, nv;  /* ranges of words: destination, location; vobjs: shape, first, count */
    uint32_t callee, thisv;         /* locations */
    uint16_t argc, dst;
    uint32_t flags;
} JSJitSnap;
#define JJ_PACKED_I32 1             /* JSObject.u.array.u1.kind */
#define JJ_PACKED_F64 2
#define JJ_STORE_VALUES 1           /* the second byte of a call of a method, or of a loop's step, whose receiver was an array: which kinds of storage it had */
#define JJ_STORE_SAW(kind) (1 << (kind))
#define JJ_ANY_STORE 3              /* of CHECK_ARR, in the place of a kind: whatever it is */
#define JJ_FB_PACKED 60             /* plus a kind of storage: the class byte of an element access that saw such an array; typed arrays have smaller numbers */
#define JJ_FB_STRING 254            /* the class byte of an element access that saw a string */
#define JJ_FB_BOTH 64               /* plus a typed array's number: that kind and plain arrays */
#define JJ_FB_MIXED 128             /* plus a typed array's number, and JJ_MIXED_F64: that kind, arrays of ints (or of doubles) and plain arrays */
#define JJ_MIXED_F64 64
#define JJ_IS_MIXED(cls) ((cls) >= JJ_FB_MIXED && (cls) < JJ_FB_STRING)
#define JV_ARRAY 0xffffffffu        /* instead of a shape: an array of its fields */
#define JV_CELL 0xfffffffeu         /* the cell of a captured variable: its value */
#define JV_FUNC 0xfffffffdu         /* a closure: the function that makes it, its bytecode, the maker's own cells it captures */
#define JV_REGEXP 0xfffffffcu       /* the object of a regexp literal: its pattern and its bytecode, both constants */
#define JV_CHAR 0xfffffffbu         /* no object: the text of one character, whose number it is made of */
#define JV_PLAIN(s) ((s) < JV_CHAR) /* an object with a shape */
typedef struct JSJitVObj { uint32_t shape, first, n, id; } JSJitVObj;

typedef struct JJOutput {
    int ok;
    const char *why;
    uint8_t *code;
    uint32_t code_len, frame_size, slots_off, save_off;
    int32_t save_at;                /* where the save area starts, from the frame pointer; it goes down from there */
    uint32_t at_cold, at_exits;     /* where the seldom taken parts of the code start, and the stubs that leave it */
    JSJitExit *exits;   uint32_t nexits;
    JSJitSite *sites;   uint32_t nsites;
    uint32_t *maps;     uint32_t nmaps;
    JSJitSnap *snaps;   uint32_t nsnaps;
    uint32_t *words;    uint32_t nwords;
    JSJitVObj *vobjs;   uint32_t nvobjs;
    uint64_t *consts;   uint32_t nconsts;
    JSJitPatch *patches; uint32_t npatches;
    JReloc *relocs;     uint32_t nrelocs;
    JReloc *marks;      uint32_t nmarks;        /* debug builds, and with JGraph.notes: where each node's code starts */
    uint8_t bare;                   /* a function of WebAssembly without a frame */
    uint32_t self_pos;              /* offset of the 8-byte JSJitCode address; JN_NONE: it is in the table */
    uint8_t uses_put_epoch, uses_iter, uses_ta_put;
    JLink *links;       uint32_t nlinks;
    JReloc *lrelocs;    uint32_t nlrelocs;      /* loads from that table: position, entry */
    JReloc *shared;     uint32_t nshared;       /* calls of shared routines: position, key */
    uint64_t *table;                /* filled in, for code that has one: behind the code, or */
    const uint8_t *mapped;          /* where the table of code belongs that is in a mapped file, and this is where that code is */
} JJOutput;

#define JJ_ARGUMENTS 0              /* the operand of special_object for an `arguments` of its own */
#define JJ_MAPPED_ARGUMENTS 1       /* of one whose elements are the parameters, in sloppy code */
#define JJ_THIS_FUNC 2              /* the operand of special_object for the function itself, */
#define JJ_NEW_TARGET 3             /* what `new.target` is, */
#define JJ_NULL_PROTO 7             /* an empty object without a prototype */
/* The number of the place at `pc` in a function with code of the length `len`, for JH_NEW_OBJECT */
#define JJ_PLACE(pc, len) (((uint64_t)(pc) * 0x9e3779b1u ^ (uint32_t)(len) * 0x85ebca6bu) >> 16 & 511)
#define JJ_NEW_NULL 0x10000         /* JH_NEW_OBJECT, in the number of the place: such a one */
#define JJ_ARG_COUNT 8              /* `arguments.length` where the object itself is not made */
#define JJ_OWN_ARGUMENTS 9          /* jj_args_kind: JJ_MAPPED_ARGUMENTS where there is no parameter, so its elements are its own; it has `callee` */
#define JJ_HOME_OBJECT 4            /* and the object its `super` starts from */

/* The registers a stub saved, as js_jit_exit reads them. */
#define JJ_NGPR 32
#define JJ_NFPR 32
typedef struct JSJitRegs {
    uint64_t g[JJ_NGPR];
    double f[JJ_NFPR];
} JSJitRegs;

/* Helpers compiled code calls: helper(ctx, a, b, c, d, e), returning a value that is borrowed, or JJ_EXCEPTION. */
enum {
    JH_JOIN3, JH_JOIN4, JH_JOIN5, JH_JOINN, JH_BINARY, JH_UNARY, JH_COMPARE, JH_TRUTHY, JH_GET_FIELD, JH_PUT_FIELD, JH_GET_ELEM, JH_PUT_ELEM, JH_GET_NAMED, JH_PUT_NAMED, JH_GET_GLOBAL, JH_PUT_GLOBAL,
    JH_GET_LENGTH, JH_CALL, JH_CONSTRUCT, JH_ARRAY_FROM, JH_CREATE_THIS, JH_ADD_SLOT, JH_ADD_RUN, JH_NEW_OBJECT, JH_NEW_FILLED, JH_TEMPLATE,
    JH_TYPEOF, JH_DELETE, JH_TO_OBJECT, JH_TO_PROPKEY, JH_THIS, JH_THROW, JH_DEFINE_FIELD,
    JH_ARRAY_CONST, JH_OBJECT_FILL, JH_CALL_NATIVE, JH_ADOPT, JH_SAME_VALUE, JH_SUPER_GET, JH_GET_SUPER, JH_FOR_IN_NEXT, JH_FOR_IN_START, JH_CTOR_DONE,
    /* called from cold paths and stubs; other signatures */
    JH_POLL, JH_STORE_SLOT, JH_STORE_ELEM, JH_BOX_F64, JH_UNBOX_F64, JH_F64_WRAP, JH_EXIT, JH_THROW_STUB, JH_STACK_OVERFLOW,
    JH_CALL_STUB, JH_CTOR_STUB, JH_SEQ, JH_SET_VAR,
    /* called like the first group */
    JH_STEP, JH_ITER_NEXT, JH_GET_PRIVATE, JH_PUT_PRIVATE, JH_CHECK_BRAND, JH_PUSH, JH_POP, JH_CHAR_AT, JH_FROM_CHAR, JH_ARR_PRISTINE, JH_ARR_INTS, JH_ARR_DOUBLES, JH_ARR_LIKE,
    JH_CONST_ARRAY, JH_REGEXP, JH_DEFINE_PRIVATE, JH_INIT_FIELDS,
    /* the frame of a function that has none, because it is built into its caller */
    JH_NEW_CELL, JH_CLOSURE, JH_LOOSE, JH_LEAVE, JH_PARK, JH_LEAVE_ARG, JH_GROW, JH_ELEM_OR, JH_HAS_ELEM, JH_SLOT_OR, JH_TYPEOF_IS, JH_APPLY, JH_APPEND, JH_SPREAD, JH_LIST_ADD, JH_ITER_CURSOR, JH_ITER_OPEN, JH_ITER_STEP, JH_ITER_CLOSE,
    JH_LEQ, JH_NEW_ARRAY, JH_MAP_GET, JH_MAP_HAS, JH_HAS_OWN, JH_HAS_OWN_OF, JH_GEN_NEXT, JH_MAPIT_NEXT, JH_MAP_PAIR, JH_MAP_STEP, JH_CODE_POINT, JH_EMPTY_STR, JH_NUM_IS, JH_IN, JH_ITER_PLAIN, JH_RE_MATCH, JH_RE_RUN, JH_RE_LIT, JH_FLAT, JH_SLICE, JH_SPLICE, JH_ADD_VAR, JH_ADD_CELL, JH_OWN_VAR, JH_OWN_CELL, JH_OWN_NONE, JH_CONCAT, JH_INDEX_OF, JH_SHIFT, JH_SUBSTR, JH_SUBSTR_HERE, JH_EVAL_NAME, JH_STR_HAS, JH_STR_CURSOR, JH_PARSE_INT, JH_STR_ADD, JH_STR_KEEP, JH_REST_PARAM, JH_ARGS_FROM, JH_DELEGATE, JH_SORT_TAKE, JH_CALL_PASSED, JH_CONSTRUCT_PASSED, JH_STR_STEP, JH_BIG_AS, JH_FAST_BOX, JH_PROMISE_NEW, JH_PROMISE_SETTLER, JH_PROMISE_SETTLE, JH_PROMISE_DONE, JH_PROMISE_REJECTER, JH_AWAIT, JH_ITER_RESULT, JH_CALL_AWAITED, JH_PROMISE_BARE, JH_ASYNC_RESULT, JH_IS_ARRAY,
    /* double functions */
    JH_FMOD, JH_POW, JH_FLOOR, JH_CEIL, JH_TRUNC, JH_RINT, JH_JSROUND, JH_FMIN, JH_FMAX,
    /* regexp matchers */
    JH_RX_GROW, JH_RX_POLL, JH_RX_ATOM, JH_RX_LOOK, JH_RX_NEG, JH_RX_BACKREF,
    /* from the seldom taken parts of the code: these keep every register but the two scratch ones, see jit_keep_stub */
    JH_K_POLL, JH_K_STORE_SLOT, JH_K_STORE_ELEM, JH_K_SET_VAR, JH_K_SEQ, JH_K_LEQ, JH_K_TRUTHY, JH_K_TYPEOF, JH_K_TYPEOF_IS, JH_K_FLAT, JH_K_GROW, JH_K_ELEM_OR, JH_K_SLOT_OR, JH_K_NOTE,
    JH_K_WHOLE, JH_K_WIDE,
#if JJ_HOST_STUB
    JH_HOST,        /* what everybody calls is called through this one: jit_host_stub */
#endif
    JH_COUNT
};
/*
 * The word such a call gets in the first scratch register: which registers its operands are in, by their place in the save area, 15 for the
 * second scratch register; then a number for the helper; and whether double registers have to be kept.
 */
#define JK_ARG(i, rank)     ((uint32_t)(rank) << 4 * (i))
#define JK_S1               15
#define JK_AUX(n)           ((uint32_t)(n) << 12)
#define JK_AUX_MAX          0x7ffff
#define JK_FP               (1u << 31)
/* The routines a file has once for all its code. The key: which one, the registers of its operands by their numbers for JK_ARG, a number of two
   bits that depends on the kind (for a comparison whether it is for "not equal", for an append how), and whether floating-point registers are in
   use. Of a call: the helper, and whether it gets its arguments as an array. */
enum { JSK_STORE_SLOT, JSK_STORE_ELEM, JSK_GROW, JSK_TRUTHY, JSK_SEQ, JSK_NOTE, JSK_HELPERS /* the table of helpers */, JSK_YOUNG /* the nursery's size classes */, JSK_N,
       JSK_CALL = JSK_N, JSK_CHARCODE,
       /* what a call does most often, and the call itself where that does not do */
       JSK_ARRAY, JSK_NEW, JSK_CELL, JSK_NATIVE, JSK_DIRECT, JSK_KINDS };
#define JSK_KEY(kind, ranks, num, fp)   ((uint32_t)(kind) << 24 | (uint32_t)(ranks) | ((uint32_t)(num) & 3) << 12 | (uint32_t)(num) >> 2 << 16 | (uint32_t)(fp) << 14)
#define JSK_NUM(key)                    ((int)((key) >> 12 & 3) | (int)((key) >> 16 & 0xff) << 2)
#define JJ_NO_ROOM      0x100           /* in the argument of J_CHECK_PLAIN: it must not have the room */
#if QJS_HEAD8
#define JJ_FLAG_EXOTIC  1
#else
#define JJ_FLAG_EXOTIC  8               /* in the word at off_flags: an object that answers by itself, or an array */
#endif
#define JJ_LOOK_BITS    11              /* js_look has 1 << this entries */
#define JJ_LOOK_NAME    2654435761u     /* js_look_slot: the factor of the name */
#define JJ_LOOK_GETTER  1               /* the kind between a value, 0, and no such property, 2 */
#define JSK_CALL_SITES  (1 << 24)       /* the first scratch register has the call's number, and the count of the arguments from here on */
#define JK_LAST             (1u << 18)      /* in the number of a store: the new value is counted already, and the old one may have its last count */
#define JK_NARROW           (1u << 17)      /* the property is a word (JJ_NARROW) */
#define JK_HOLE             1               /* in the number of JH_K_STORE_ELEM: the result says whether there is a hole, and then nothing was done */
#define JK_NAME             2               /* the number of JH_K_FLAT for J_NAME */
#define JK_TICK             (1u << 30)      /* JH_K_POLL, whose number is the site: the loop counts in jit_tick */
#define JK_SITE_MAX         0x3fffffff
enum { JIT_POLL_EVERY = 256 };
_Static_assert(JH_COUNT <= 192, "helper table size");

/* ---- decoding ---- */
typedef struct JIns {
    uint8_t op, nv;
    uint32_t pc, next;
    int32_t v[JJ_MAX_OPERANDS];     /* operands; registers as numbers, branch targets as addresses */
} JIns;
void jj_decode_init(JJLayout *lay, JJDec *d);
int jj_decode(const JJLayout *lay, const uint8_t *code, uint32_t len, uint32_t pc, JIns *ins);

#define JJ_JOIN_MAX 16              /* pieces of a string made at once */

/* Does the call pass its operands behind the first two in memory: helper(ctx, in0, in1, window, count)? */
/* A call from compiled code of a function that is given fewer arguments than it declares fills them up itself to this many. */
#define JJ_PAD_ARGS 4

static inline int jj_windowed(const JNode *n)
{
    return n->op == J_CALL_W || n->op == J_CALL_D || (n->op == J_CALL_A && (n->aux == JH_NEW_FILLED || n->aux == JH_ARRAY_FROM || n->aux == JH_ARGS_FROM || n->aux == JH_CLOSURE)) ||
           (n->op == J_CALL_P && n->aux == JH_JOINN);
}
/* A sum or difference of ints that is left with the operands it had when it does not fit: its result may take the place of one of them, as the way
   out takes the other operand off again. */
#define jj_undoable(g, n) (((n)->op == J_IADD || (n)->op == J_ISUB) && !((n)->flags & NF_KNOWN) && (n)->in[0] != (n)->in[1])
static inline int jj_is_const(const JNode *n)
{
    return n->op == J_CONST || n->op == J_CONST_I32 || n->op == J_CONST_F64 || n->op == J_CONST_BOOL;
}
#define JJ_MAP_WORD (1u << 24)      /* in the list of the slots the collector looks at: a word (R_WORD) */
/* A value the collector has to know about. */
static inline int jj_counted(const JNode *n)
{
    return n->rep == R_OBJ || ((n->rep == R_TAG || n->rep == R_WORD) && (n->type & JT_COUNTED));
}

/* ---- entry points of the parts ---- */
int jj_build(JGraph *g, JJInput *in);
void jj_passes(JGraph *g);
void jj_join_selects(JGraph *g);
int jj_regalloc(JGraph *g, JAlloc *al);
int jj_vectorize(JGraph *g);         /* loops over arrays (quickjs-jit-vec.c) */
int jj_lower(JGraph *g, JAlloc *al, JJOutput *out);
const uint8_t *jj_shared(JJArena *a, const JJLayout *lay, uint32_t key, uint32_t *plen);     /* a routine that code calls by ja_call_shared */
int jj_compile(JJInput *in, JJOutput *out);
int jj_verify(JGraph *g, const char *when);
void jj_dump(JGraph *g, const char *when);
/* 0: has an instruction the optimizer cannot translate; 1: needs no frame; 2: runs on the interpreter's frame */
int jj_supported(const JJLayout *lay, const uint8_t *code, uint32_t len);
/* Can code that starts at the function's start do without the interpreter's frame, although some instructions want one? */
int jj_bare(const JJLayout *lay, const uint8_t *code, uint32_t len, uint32_t nargs, int argset, int ctor);
int jj_cond_branch(const JIns *s);
int jj_flow(const JIns *s, int32_t *tgt, int32_t *handler);
/* The registers the instruction at `pc` reads and writes when it runs without a frame (JH_LOOSE), in the order of its operands there. */
int jj_step_regs(const JJLayout *lay, const uint8_t *code, uint32_t len, uint32_t pc, int *r, int *nr, int *w, int *nw);
#define JJ_STEP_REGS 16
#define JIT_FORIN_SPARES 4

/* ---- code memory (quickjs-jit-mem.c) ---- */
typedef struct JSJitMem JSJitMem;
JSJitMem *js_jit_mem_new(size_t limit, const void *near_addr, JSJitHost *host);
void js_jit_mem_free_all(JSJitMem *m);
void *js_jit_mem_alloc(JSJitMem *m, size_t size, int region);
void js_jit_mem_free(JSJitMem *m, void *p, size_t size);
size_t js_jit_mem_used(const JSJitMem *m);
void js_jit_mem_span(const JSJitMem *m, uintptr_t *lo, uintptr_t *hi);      /* where all its code is and will be */
void js_jit_mem_set_limit(JSJitMem *m, size_t limit);
int js_jit_mem_begin(JSJitMem *m, void *p, size_t size);
void js_jit_mem_end(JSJitMem *m);
int js_jit_link_call(JSJitMem *m, uint8_t *at, const void *target);
int js_jit_link_jump(JSJitMem *m, uint8_t *at, const void *target);
int js_jit_link_helper(JSJitMem *m, uint8_t *at, const void *target, int tail);       /* a call, or a jump, that the optimizer wrote */


#endif /* QUICKJS_JIT_IR_H */
