/*
 * WebAssembly: what the reader of modules, the compiler and the run time share.
 *
 * Nothing here knows the engine: a reference is a 64-bit word. So the tool that compiles modules on a build machine links the reader and the
 * compiler alone.
 */
#ifndef QUICKJS_WASM_H
#define QUICKJS_WASM_H

#include <stdint.h>
#include <stddef.h>
#include "quickjs-jit.h"

#if QJS_WASM

/*
 * With QJS_WASM_GUARD compiled code does not compare addresses with the size of the memory. All addresses 32 bits and an offset can name are taken
 * for each memory, and those behind its size cannot be read or written: the processor's fault becomes the trap (jw_fault in quickjs-wasm-rt.inc).
 * That takes JW_GUARD_SIZE of address space for each memory and a handler for SIGSEGV and SIGBUS. iOS gives apps too few addresses for it. On
 * Android an app's crash reporter has a handler for these signals too: jw_guard makes ours the first one to be asked, and it passes on what is
 * not ours.
 */
#ifndef QJS_WASM_GUARD
#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif
#if defined(__linux__) || defined(_WIN32) || (defined(__APPLE__) && TARGET_OS_OSX)
#define QJS_WASM_GUARD 1
#else
#define QJS_WASM_GUARD 0
#endif
#endif
/* Structs, arrays and small integers as references, which toolchains for languages with a collector use. */
#ifndef QJS_WASM_GC
#define QJS_WASM_GC 0
#endif
#define JW_GUARD_SIZE   (((size_t)6 << 30) + 65536)     /* an address below 4 GB, an offset below 2 GB, and the access */
#define JW_GUARD_FRONT  65536                           /* and in front of it: an address with a negative number added */

/*
 * Blocks for what is kept of a module, for the check of it and for the interpreter. An engine that only interprets modules does all of this on the thread of
 * the runtime, so there they come from the runtime's allocator, are counted by it and end with the runtime: jw_memory_of says for which runtime the
 * next ones are, jw_memory_as that they are for the one that `block` is of. The compiler works on threads of its own, and its tool has no runtime:
 * they use the C library.
 */
#if QJS_WASM_INTERPRET
void *jw_malloc(size_t size);
void *jw_calloc(size_t count, size_t size);
void *jw_realloc(void *ptr, size_t size);
void jw_free(void *ptr);
#else
#define jw_malloc   malloc
#define jw_calloc   calloc
#define jw_realloc  realloc
#define jw_free     free
#endif

JSJitHost *jw_memory_host(void);  /* of the runtime that jw_memory_of named, or NULL */

/* ---- limits: those of the JavaScript interface's specification, but for the memory ---- */
#define JW_MAX_MODULE       (1u << 30)
#define JW_MAX_TYPES        1000000
#define JW_MAX_FUNCS        1000000
#define JW_MAX_IMPORTS      100000
#define JW_MAX_EXPORTS      1000000
#define JW_MAX_GLOBALS      1000000
#define JW_MAX_TAGS         1000000
#define JW_MAX_SEGMENTS     100000
#define JW_MAX_TABLES       100
#define JW_MAX_MEMS         100
#define JW_MAX_TABLE        10000000
#define JW_MAX_BODY         7654321
#define JW_MAX_LOCALS       50000
#define JW_MAX_PARAMS       1000
#define JW_MAX_RESULTS      1000
#define JW_MAX_FIELDS       10000
#define JW_MAX_DEPTH        63          /* supertypes a type may have */
#define JW_PAGE             65536u
#define JW_MAX_PAGES_DECL   65536u      /* what a module may ask for */
#define JW_MAX_PAGES        32767u      /* what it gets: an ArrayBuffer has 31 bits for its length */
#define JW_MAX_EXPR         32          /* values a constant expression may have waiting before memory is needed for them */

/* ---- types ---- */
/* The byte of a type. That of a reference to one of the module's types is what the type is, and more is above it. */
enum { JWT_I32 = 0x7f, JWT_I64 = 0x7e, JWT_F32 = 0x7d, JWT_F64 = 0x7c, JWT_V128 = 0x7b, JWT_NOEXN = 0x74, JWT_NOFUNC = 0x73, JWT_NOEXTERN = 0x72,
       JWT_FUNCREF = 0x70, JWT_EXTERNREF = 0x6f, JWT_EXNREF = 0x69,
       JWT_NONE = 0x71, JWT_ANYREF = 0x6e, JWT_EQREF = 0x6d, JWT_I31REF = 0x6c, JWT_STRUCT = 0x6b, JWT_ARRAY = 0x6a,
       JWT_I8 = 0x78, JWT_I16 = 0x77,       /* of fields only */
       JWT_ANY = 0,                 /* in code that is not reached: any value, */
       JWT_REF = 1 };               /* or any reference */
typedef uint32_t JWVal;
#define JWR_NONNULL     0x100u
#define JWR_MUT         0x200u      /* of a field: it can be written */
#define JWR_SHIFT       10          /* above it, the number of the type plus one */
static inline uint32_t jw_kind(JWVal t) { return t & 0xff; }
static inline int jw_is_ref(JWVal t) { return (jw_kind(t) >= JWT_EXNREF && jw_kind(t) <= JWT_NOEXN) || t == JWT_REF; }
/* What a value looks like at run time: of a reference, the type that all others it could have are part of. */
static inline int jw_top(JWVal t)
{
    switch (jw_kind(t)) {
    case JWT_NOFUNC: return JWT_FUNCREF;
    case JWT_NOEXTERN: return JWT_EXTERNREF;
    case JWT_NOEXN: return JWT_EXNREF;
    case JWT_NONE: case JWT_EQREF: case JWT_I31REF: case JWT_STRUCT: case JWT_ARRAY: return JWT_ANYREF;
    default: return (int)jw_kind(t);
    }
}
/* in the registers of floating-point numbers */
static inline int jw_is_fp(int t) { return t == JWT_F32 || t == JWT_F64 || t == JWT_V128; }

enum { JWK_FUNC, JWK_TABLE, JWK_MEMORY, JWK_GLOBAL, JWK_TAG };       /* of imports and exports */

typedef struct JWType {
    uint32_t np, nr;
    JWVal *v;                       /* the parameters, then the results; or the fields, or what an array is made of: np of them */
    uint32_t *off;                  /* of a struct: where each field is in an object, then the size of all */
    uint32_t depth;                 /* the number of its supertypes */
    uint32_t super;                 /* the type it is a subtype of, plus one */
    uint32_t canon;                 /* the first type of the module that is the same: references to types have only these */
    uint32_t group, ngroup;         /* the types it was defined with: the first one, and how many */
    uint8_t vec;                    /* one of them is a vector or an exception, which JavaScript cannot have */
    uint8_t open;                   /* it may have subtypes */
    uint8_t kind;                   /* JWT_FUNCREF, JWT_STRUCT or JWT_ARRAY */
    uint8_t refs;                   /* a struct or an array with references in it */
    uint8_t simple;                 /* they are all of the kind `any`, for which null is 0 */
    uint32_t nat, *at;              /* a type of the runtime that is a struct: where the references are */
} JWType;

typedef struct JWExpr { uint32_t off, end; } JWExpr;        /* a constant expression, in the bytes of the module */
typedef struct JWName { uint32_t off, len; } JWName;
typedef struct JWImport { JWName mod, name; uint8_t kind; uint32_t idx; } JWImport;     /* idx: among the things of its kind */
typedef struct JWExport { JWName name; uint8_t kind; uint32_t idx; } JWExport;
typedef struct JWLimits { uint32_t min, max; uint8_t has_max, wide /* addresses and sizes are i64 */, threads /* a memory that is shared with other threads */; } JWLimits;
/* shared: imported or exported; changed: code writes to it, which is known once all functions have been checked */
typedef struct JWTableT { JWVal type; uint8_t shared, changed, filled; JWLimits lim; JWExpr init /* if filled */; } JWTableT;
/* shared: mutable, and imported or exported: its value is in a cell others can reach */
typedef struct JWGlobalT { JWVal type; uint8_t mut, shared; JWExpr init; } JWGlobalT;
typedef struct JWBody { uint32_t off, len; } JWBody;

enum { JWS_ACTIVE, JWS_PASSIVE, JWS_DECLARED };
enum { JWI_NULL, JWI_FUNC, JWI_GLOBAL, JWI_MADE /* number `idx` of JWModule.made */ };
typedef struct JWItem { uint8_t kind; uint32_t idx; } JWItem;
typedef struct JWElem { uint8_t mode; JWVal type; uint32_t table; JWExpr at; uint32_t n; JWItem *v; } JWElem;
typedef struct JWData { uint8_t mode; uint32_t mem; JWExpr at; uint32_t off, len; } JWData;

enum { JWD_REF = 1, JWD_TRY = 2 };          /* code may take a reference to it; it catches exceptions, which is known once it has been read */

typedef struct JWModule {
    uint32_t refs;
    uint8_t *bytes;
    uint32_t len;
    JWType *types;          uint32_t ntypes;
    uint32_t *ftype;        uint32_t nfuncs, nimpf;     /* the type of each function; the imported ones come first, as for all kinds */
    JWBody *body;                                       /* nfuncs - nimpf */
    uint8_t *declared;                                  /* per function: JWD_* */
    JWTableT *tables;       uint32_t ntables, nimpt;
    JWLimits *mems;         uint32_t nmems, nimpmem;
    JWGlobalT *globals;     uint32_t nglobals, nimpg;
    uint32_t *tags;         uint32_t ntags, nimptags;   /* the type of each */
    JWImport *imports;      uint32_t nimports;
    JWExport *exports;      uint32_t nexports;
    JWElem *elems;          uint32_t nelems;
    JWData *datas;          uint32_t ndatas;
    struct JWMade { JWExpr x; JWVal type; } *made;      /* the items of element segments that make something */
    uint32_t nmade, capmade;
    uint8_t has_count;      uint32_t count;             /* the number of data segments, when the module says it in front of the code */
    uint8_t has_start;      uint32_t start;
    /* where the parts of an instance are, see JWInstance */
    uint32_t off_sigs, off_globals, off_tabs, off_mems, inst_size;
    char err[160];
    uint8_t seen;                                       /* all functions have been checked */
    uint8_t stops;                                      /* it is interpreted, by code that can stop in front of each instruction */
    uint32_t script;                                    /* the number a debugger knows it by, or 0 */
    uint32_t *sigs;                                     /* the run time's: the number of each type there, or NULL */
    void *code;                                         /* the run time's: the code there is for its functions */
    uint8_t js_string;                                  /* the engine gives the functions of wasm:js-string */
    char *consts;           size_t nconsts;             /* imports from the module of this name are strings: their own names; or NULL */
    void *shared;                                       /* the embedding interface's: who has the bytes instead, or NULL */
} JWModule;

/* ---- what code sees at run time ---- */

/* Anything that can be called. */
typedef struct JWFunc {
    const void *code;
    void *inst;                     /* for the context register: the instance, or for a function of JavaScript this struct itself */
    uint32_t sig;                   /* the number its type has in this runtime */
    uint32_t idx;                   /* its number in its module, and the marks */
    void *link;                     /* its function object, not counted; of a copy: the original */
} JWFunc;
_Static_assert(sizeof(JWFunc) == 32, "code multiplies by it");
#define JWF_HOST    0x80000000u     /* a function of JavaScript */
#define JWF_COPY    0x40000000u     /* an imported function of another instance */
#define JWF_IDX     0x3fffffffu

typedef struct JWTabRef { uint64_t *v; uint64_t n; } JWTabRef;
typedef struct JWMemRef { uint64_t size; uint8_t *base; } JWMemRef;     /* the first one is the start of the instance */

/* A table of functions that is neither imported nor exported has, behind its first `min` entries, one of these for each of them: called like a
   JWFunc, but with the address of the code at hand. An entry without a function traps. */
typedef struct JWPair { const void *code; JWFunc *f; } JWPair;
#define JW_MAX_PAIRS    65536
static inline uint32_t jw_off_pairs(uint32_t min) { return (8 * min + 15) & ~15u; }

/* An object of wasm: what the engine's collector needs, the type (the run time's JWType), then the fields, or the length of an array and behind
   it the elements. Numbers take the bytes they have, references 8. */
#define JW_OBJ_COUNT    (-4)        /* the references to it, an int32_t */
#define JW_OBJ_TYPE     16
#define JW_OBJ_FIELDS   24
#define JW_OBJ_LEN      24
#define JW_OBJ_ELEMS    32
#define JW_SUPERS       8           /* the list of the types a type is of has at least so many entries, so that shallow types need no look at its length */
/* What is known about the reference of a test, and what is wanted. */
enum { JW_ISA_NULL = 1 /* null is of the type */, JW_ISA_NONNULL = 2 /* it is not null */, JW_ISA_OBJECT = 4 /* it is an object if it is not null */,
       JW_ISA_KIND = 8 /* any struct, any array, or an integer */ };
/* What a field or an element takes. */
static inline uint32_t jw_size_of(JWVal t)
{
    switch (jw_kind(t)) {
    case JWT_I8: return 1;
    case JWT_I16: return 2;
    case JWT_I32: case JWT_F32: return 4;
    case JWT_V128: return 16;
    default: return 8;
    }
}
/* The type its value has in code. */
static inline JWVal jw_field_type(JWVal t) { return jw_kind(t) == JWT_I8 || jw_kind(t) == JWT_I16 ? JWT_I32 : t & ~JWR_MUT; }

/* A reference of the kinds `any` has, by its upper 16 bits: 0 an object of wasm, or null when all is 0; 1 an object of JavaScript; 2 one of its ints
   that is no i31; else it is JavaScript's value as the engine has it, and an i31 is the int. */
#define JW_ANY_OBJ      1
#define JW_ANY_INT      2
#define JW_I31          (7ull << 48)

#if QJS_WASM_GC
#define JW_GC_HELPERS(X) X(OBJ_NEW) X(REF_SET) X(ARR_FILL) X(ARR_COPY) X(ARR_DATA) X(ARR_ELEM) X(REF_TEST) X(TO_ANY) X(TO_EXTERN)
#else
#define JW_GC_HELPERS(X)
#endif
/* C functions code calls: helper(instance, ...). Those that can fail do not come back then. */
#define JW_HELPERS(X) \
    X(MEM_GROW) X(MEM_FILL) X(MEM_COPY) X(MEM_INIT) X(DATA_DROP) \
    X(TAB_SET) X(TAB_GROW) X(TAB_FILL) X(TAB_COPY) X(TAB_INIT) X(ELEM_DROP) \
    X(REF_FUNC) X(GLOBAL_SET) X(THROW) X(THROW_REF) X(CAUGHT) X(RAISE) X(CHECK_SIG) X(ATOMIC) X(WAIT) \
    JW_GC_HELPERS(X)
enum {
#define X(n) JWH_##n,
    JW_HELPERS(X)
#undef X
    JWH_COUNT
};

/* Behind it: JWFunc[nfuncs], uint32_t[ntypes], uint64_t[nglobals][2], JWTabRef[ntables], JWMemRef[nmems - 1]. Prepared code has all offsets in it: raise
   JW_LAYOUT_VERSION with every change to this or to what is behind it, to the helpers, or to the way calls are made. */
#define JW_LAYOUT_VERSION 17
typedef struct JWInstance {
    uint64_t mem_size;              /* bytes */
    uint8_t *mem_base;
    uint64_t mem_near;              /* an access that starts below this and ends at most JW_NEAR behind its start is inside. A memory never gets
                                       smaller, so an old value is good too: who finds an address above it looks at mem_size. On arm64 compiled code has
                                       it in JW_NEAR_REG */
    uint64_t stack_limit;
    int32_t poll, poll_loops;       /* turns left until the next look at what waits: one count for functions and one for loops, as each step of a
                                       count waits for the one before it, and a small function in a loop would wait twice */
    const void *stub_trap;          /* jumped to, with the kind in the first scratch register */
    const void *stub_poll;          /* keeps every register but the scratch ones */
    uint64_t *results;              /* where the results of a call go that come after the first one: 16 bytes for each */
    const void *helper[JWH_COUNT];
    struct JWOwner *own;            /* what only the run time needs */
} JWInstance;
#define JW_OFF_FUNCS ((uint32_t)((sizeof(JWInstance) + 15) & ~(size_t)15))
#ifndef JW_POLL_EVERY
#define JW_POLL_EVERY 10000
#endif
#define JW_NEAR     4096
#define JW_NEAR_REG 28              /* arm64. No function saves it or holds a value in it */
static inline uint64_t jw_near_end(uint64_t size) { return size < JW_NEAR ? 0 : size - JW_NEAR + 1; }
_Static_assert(offsetof(JWInstance, mem_size) == offsetof(JWMemRef, size) && offsetof(JWInstance, mem_base) == offsetof(JWMemRef, base), "jw_off_mem");
_Static_assert(offsetof(JWInstance, mem_near) == 16, "the assembler code in quickjs-wasm-rt.inc knows");
#define JW_TICKS        1024        /* a loop without calls or other loops in it counts so many turns in a register, */
#define JW_TICKS_COST   8           /* then takes this off the instance's poll counter; */
#define JW_TICKS_NONE   4096        /* one that is known to be over after so many is not counted, as whatever is around it is */

enum { JWTR_UNREACHABLE, JWTR_MEMORY, JWTR_DIV_ZERO, JWTR_DIV_OVER, JWTR_FLOAT, JWTR_TABLE, JWTR_CALL, JWTR_STACK, JWTR_TABLE_ACCESS, JWTR_REM_ZERO, JWTR_NULL, JWTR_ARRAY, JWTR_CAST, JWTR_UNALIGNED, JWTR_UNSHARED, JWTR_WAIT,
    /* of what the engine does for the code */ JWTR_DATA_SEG, JWTR_ELEM_SEG, JWTR_RETHROW, JWTR_COUNT,
    /* and with it: */ JWTR_BARE = 0x100,      /* the function has no frame */
    JWTR_FAULT = 0x200 };                   /* the processor found it: nobody knows whether it has one */

/* ---- code compiled beforehand (jit/wasmc.c writes it) ---- */
#define JW_UNIT_MAGIC 0x314d5341574a5351ull     /* "QSJWASM1" */
enum { JW_ARCH_X64 = 1, JW_ARCH_ARM64 = 2, JW_ARCH_GUARD = 16, JW_ARCH_GC = 32 /* the instance has the helpers for objects */ };
#define JW_ARCH_CPU ((JJ_X64 ? JW_ARCH_X64 : JW_ARCH_ARM64) | (QJS_WASM_GC ? JW_ARCH_GC : 0))
#define JW_ARCH (JW_ARCH_CPU | (QJS_WASM_GUARD ? JW_ARCH_GUARD : 0))     /* what code is made for */
typedef struct JWSaved {
    uint8_t sum[32];                /* BLAKE2b-256 of the module's bytes */
    uint64_t len, nfuncs, size;     /* of the module; without the imported ones; of the code */
    const uint32_t *offs;           /* nfuncs: where each function starts */
    const uint8_t *code;
} JWSaved;
typedef struct JWUnit {
    uint64_t magic;
    uint32_t version, arch;
    uint64_t n;
    const JWSaved *v;
} JWUnit;

/* ---- the reader (quickjs-wasm-parse.c) ---- */
/* `bytes` from malloc become the module's in any case. NULL when there is no memory; else look at `err`, which is empty for a good module. */
JWModule *jw_parse(uint8_t *bytes, uint32_t len);
void jw_module_free(JWModule *m);           /* gives back one reference */
void jw_blake2b(uint8_t out[32], const uint8_t *p, size_t n);
static inline uint32_t jw_off_func(uint32_t i) { return JW_OFF_FUNCS + 32 * i; }
static inline uint32_t jw_off_sig(const JWModule *m, uint32_t i) { return m->off_sigs + 4 * i; }
static inline uint32_t jw_off_global(const JWModule *m, uint32_t i) { return m->off_globals + 16 * i; }
static inline uint32_t jw_off_mem(const JWModule *m, uint32_t i) { return i == 0 ? 0 : m->off_mems + 16 * (i - 1); }
static inline uint32_t jw_off_tab(const JWModule *m, uint32_t i) { return m->off_tabs + 16 * i; }

/* The size of a memory, which another thread may write when the memory is shared. */
#define JW_SIZE(x) __atomic_load_n(&(x), __ATOMIC_RELAXED)

/* What is behind the prefix 0xfe: waiting and waking, then groups of seven, one for each kind of value: a load, a store, and what reads and writes at
   once. */
enum { JWA_NOTIFY = 0, JWA_WAIT32 = 1, JWA_WAIT64 = 2, JWA_FENCE = 3, JWA_LOAD = 0x10, JWA_STORE = 0x17, JWA_ADD = 0x1e, JWA_SUB = 0x25, JWA_AND = 0x2c, JWA_OR = 0x33, JWA_XOR = 0x3a,
       JWA_XCHG = 0x41, JWA_CMPXCHG = 0x48, JWA_END = 0x4f };
static inline int jw_atomic_log(uint32_t op) { return op < JWA_LOAD ? op == JWA_WAIT64 ? 3 : 2 : "\2\3\0\1\0\1\2"[(op - JWA_LOAD) % 7]; }
static inline int jw_atomic_wide(uint32_t op) { return op < JWA_LOAD ? op == JWA_WAIT64 : 0x72 >> (op - JWA_LOAD) % 7 & 1; }      /* the value is an i64 */

/* Walks over bytes; the first error stays, and after it everything reads as 0. */
typedef struct JWRd {
    const uint8_t *start, *p, *end;
    const char *err;
    uint32_t at;                    /* where the error is */
} JWRd;
void jw_fail(JWRd *r, const char *err);
uint32_t jw_u8(JWRd *r);
uint32_t jw_u32(JWRd *r);
uint64_t jw_u64(JWRd *r);
/* No memory and no table reaches this address, so it stands for all that do not fit in 32 bits. */
static inline uint32_t jw_clamp(uint64_t v) { return v > UINT32_MAX ? UINT32_MAX : (uint32_t)v; }
int32_t jw_s32(JWRd *r);
int64_t jw_s33(JWRd *r);
int64_t jw_s64(JWRd *r);
const uint8_t *jw_take(JWRd *r, uint32_t n);
int jw_utf8(const uint8_t *p, const uint8_t *end);  /* is it well-formed? */
JWVal jw_valtype(const JWModule *m, JWRd *r);
JWVal jw_heaptype(const JWModule *m, JWRd *r);      /* the type of references to it that may be null */
static inline JWVal jw_ref_to(const JWModule *m, uint32_t type) { return m->types[type].kind | JWR_NONNULL | (m->types[type].canon + 1) << JWR_SHIFT; }

/* Has the module a type `i`, and is it one of functions? */
static inline int jw_is_ftype(const JWModule *m, uint32_t i) { return i < m->ntypes && m->types[i].kind == JWT_FUNCREF; }

/* Is every value of type `a` one of type `b`? `super` gives the number, plus one, of what a type is a subtype of. */
typedef uint32_t JWSuper(const void *of, uint32_t type);
int jw_subtype(JWVal a, JWVal b, JWSuper *super, const void *of);
int jw_sub(const JWModule *m, JWVal a, JWVal b);
int jw_subs(const JWModule *m, uint32_t n, const JWVal *a, const JWVal *b);
int jw_defaults(const JWType *t);           /* can all fields be 0 or null? */

/* Groups of types as lists of numbers. Two groups are the same types when their lists are. */
typedef struct JWGroups {
    struct { uint32_t hash, at, len, first; } *tab;
    uint32_t cap, used;
    uint32_t *keys, nkeys, capkeys;
} JWGroups;
/* The number the first type of module's group `g` has, which is `first` if there was no such group yet. `map`: the numbers its other types have, or
   NULL. -1 without memory. */
int64_t jw_group(JWGroups *gs, const JWModule *m, uint32_t g, const uint32_t *map, uint32_t first);
void jw_groups_free(JWGroups *gs);

/* Opcodes of constant expressions; the builder has the others. */
enum { JWO_END = 0x0b, JWO_GLOBAL_GET = 0x23, JWO_I32_CONST = 0x41, JWO_I64_CONST = 0x42, JWO_F32_CONST = 0x43, JWO_F64_CONST = 0x44, JWO_SIMD = 0xfd, JWO_V128_CONST = 12,
       JWO_I32_ADD = 0x6a, JWO_I32_SUB = 0x6b, JWO_I32_MUL = 0x6c, JWO_I64_ADD = 0x7c, JWO_I64_SUB = 0x7d, JWO_I64_MUL = 0x7e,
       JWO_REF_NULL = 0xd0, JWO_REF_FUNC = 0xd2, JWO_GC = 0xfb };
/* and of those behind the prefix JWO_GC */
enum { JWG_STRUCT_NEW = 0, JWG_STRUCT_DEFAULT = 1, JWG_ARRAY_NEW = 6, JWG_ARRAY_DEFAULT = 7, JWG_ARRAY_FIXED = 8, JWG_TO_ANY = 26, JWG_TO_EXTERN = 27, JWG_I31 = 28 };
/* An i31 with the lower bits of `v`. */
static inline uint64_t jw_i31(uint32_t v) { return JW_I31 | (uint32_t)((int32_t)(v << 1) >> 1); }

/* What the operations behind the prefix 0xfd take and give, by their numbers from 0 to JV_LAST: 'u' a vector, 'b' two, 't' three; 's' a vector and
   an int for a shift; 'i' a vector, and the result is an int; '.' there is none, or it is one with an immediate operand. */
extern const char jw_vsig[];

/* ---- the validator (quickjs-wasm-code.c, -build.c) ---- */
typedef struct JWComp JWComp;
JWComp *jw_comp_new(const JWModule *m);     /* for use by one thread */
void jw_comp_guard(JWComp *c, int on);      /* make code for engines with QJS_WASM_GUARD only, or code for all; at first as this build has it */
void jw_comp_free(JWComp *c);
/* Check the body of function `i`, without the imported ones. 0: `err` says what is wrong. */
int jw_validate(JWComp *c, uint32_t i, char *err, size_t nerr);

/* ---- the compiler (with quickjs-wasm-opt.c); not there in an engine that makes no code ---- */
extern const char jw_build_id[];            /* another one whenever the compiler may make other code */
typedef struct JWCall { uint32_t at, func; } JWCall;        /* a call or jump inside the module: where its target goes, and the function */
typedef struct JWCode { const uint8_t *code; uint32_t len; const JWCall *calls; uint32_t ncalls; } JWCode;
/* Compile it. `direct`: calls inside the module are made straight to the function, and `calls` names them; else through its JWFunc. The result
   is valid until the next call. */
int jw_compile(JWComp *c, uint32_t i, int direct, JWCode *out, char *err, size_t nerr);
/* Which instruction each piece of a function's code is for: it is compiled once more, as nobody needs that before there is a backtrace. `len`: the
   length its code has, or the room it takes; NULL if other code comes out, or without memory. From malloc. */
typedef struct JWPlaces {
    uint32_t n;
    uint8_t bare;                               /* it has no frame */
    struct JWPlace *places;
    struct { uint32_t pos, place; } v[];        /* by the position in the code; the place in `places`, plus one, or 0 */
} JWPlaces;
JWPlaces *jw_places_of(JWComp *c, uint32_t i, int direct, uint32_t len);
/* Compile all functions of the module into one block from malloc, each at offs[i]. */
uint8_t *jw_compile_all(JWComp *c, uint32_t *offs, uint32_t *size, char *err, size_t nerr);

#endif /* QJS_WASM */
#endif /* QUICKJS_WASM_H */
