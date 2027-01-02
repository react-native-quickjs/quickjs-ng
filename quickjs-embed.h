/*
 * QuickJS: the interface for programs that embed the engine deeply
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */
/*
 * A host that has an object model of its own (V8's interface is one) needs more of the engine than quickjs.h gives: values that it holds without
 * counting them, objects whose memory it lays out itself, functions that are called without a wrapper, property hooks, scripts and modules known
 * by identity, queues of jobs, weak references with a notice, and the state of the collector.
 *
 * The functions are there in builds with QJS_EMBED (CMake: -DQJS_EMBED=ON). Without it nothing of this is compiled. It is made for the register VM
 * (QJS_REGVM) and NaN boxed values (QJS_NAN_BOXING64); with the stack VM, also of 32 bits, a CallSite does not know `this`, interceptors
 * are not asked for a property that the object has itself, and a JSValue may be larger than a word.
 *
 * Ownership is that of quickjs.h: a JSValue parameter is consumed, a JSValueConst is borrowed, a returned JSValue belongs to the caller. "Out"
 * pointers of type JSValue * receive owned values. Unless it says otherwise, a function may allocate, and so is a safepoint, where the engine may
 * collect; it runs on the runtime's thread, returns -1 or JS_EXCEPTION with the exception pending, and does not run user code.
 *
 * A safepoint frees each value that no count, no slot of the host state and no running JS names.
 */
#ifndef QUICKJS_EMBED_H
#define QUICKJS_EMBED_H

#include "quickjs.h"

#ifdef __cplusplus
extern "C" {
#endif

#define QJS_EMBED_VERSION 1

/* ---- Counts and adopting --------------------------------------------------- */

/* True for values behind which there is counted memory. */
static inline bool qjs_is_counted(JSValueConst v)
{
#if QJS_NAN_BOXING64
    return (uint32_t)((uint64_t)v >> 48) < 7;
#else
    return JS_VALUE_HAS_REF_COUNT(v);
#endif
}
/* Parks a value whose count just reached zero as far as its word says. Not a safepoint. */
JS_EXTERN void JS_CountReachedZero(JSRuntime *rt, JSValue v);

/* Takes a count. This is the only right way to do it: an object of the nursery has to be recorded. */
static inline JSValue qjs_dup(JSRuntime *rt, JSValueConst v)
{
    return JS_DupValueRT(rt, v);
}

/* Gives a count back. The value stays valid while a slot names it, and until the
   next safepoint otherwise. */
static inline void qjs_uncount(JSRuntime *rt, JSValue v)
{
    if (qjs_is_counted(v)) {
        /* the count is the word before the block */
#if defined(QJS_HEAD8) && QJS_HEAD8
        int16_t *count = (int16_t *)(uintptr_t)((uint64_t)v & 0xffffffffffffULL) - 2;
#elif QJS_NAN_BOXING64
        int32_t *count = (int32_t *)(uintptr_t)((uint64_t)v & 0xffffffffffffULL) - 1;
#else
        int32_t *count = (int32_t *)JS_VALUE_GET_PTR(v) - 1;
#endif

        if (--*count == 0)
            JS_CountReachedZero(rt, v);
    }
}

/* ---- The state that host and engine share ---------------------------------- */

/* Lies in the host's memory. The slots in [base, top) hold values without
   counting them; the engine reads them at each safepoint. `base` may change only
   while the engine is not running. */
typedef struct QJSHostState {
    JSValue *top;          /* [base, top) are roots */
    JSValue *base;
    JSContext *ctx;        /* the engine sets ctx and ctx_slot when it switches */
    JSValue *ctx_slot;     /* = JS_GetContextHostSlot(ctx) */
    void *native_frame;    /* C stack address of the innermost call from JS into
                              a host function or interceptor, NULL if none; the
                              engine saves and restores it */
    JSRuntime *rt;
    JSValue *limit;        /* the end of the memory for slots: a call that needs
                              more throws a RangeError, as for too many nested
                              calls. NULL: not checked */
} QJSHostState;

/* Call right after JS_NewRuntime. `hs` must outlive the runtime. Without it the
   runtime has a small state of its own. */
JS_EXTERN void JS_SetHostState(JSRuntime *rt, QJSHostState *hs);
JS_EXTERN QJSHostState *JS_GetHostState(JSRuntime *rt);
/* A slot in the context, with a counted value, for the host's object that
   stands for the context. The collector marks it. */
JS_EXTERN JSValue *JS_GetContextHostSlot(JSContext *ctx);
JS_EXTERN void JS_SetContextHostValue(JSContext *ctx, JSValue v);

/* ---- Host objects ---------------------------------------------------------- */

#define QJS_CLASS_HOST 96                  /* internal fields */
#define QJS_CLASS_HOST_EXOTIC 97           /* and interceptors */
#define QJS_CLASS_HOST_DATA 98             /* one payload, no fields */
#define QJS_CLASS_HOST_FUNCTION 99         /* JS_NewHostFunction */
#define QJS_CLASS_HOST_CALLABLE 100        /* as HOST, and can be called */
#define QJS_CLASS_HOST_CALLABLE_EXOTIC 101 /* as HOST_EXOTIC, and can be called */

/* Where the class id (uint16_t) of an object is, where its class data starts,
   and how large it is without fields and properties, in bytes from the address
   that is the value of the object. The engine's build says with QJS_SHAPE32 and
   QJS_HEAD8, which are to be defined as they were for it, which layout objects
   have: with either the class id is that of the object's shape. */
#if defined(QJS_HEAD8) && QJS_HEAD8
#define QJS_SHAPE_CLASS_ID_OFFSET 34
#define QJS_OBJECT_DATA_OFFSET 0
#define QJS_OBJECT_SIZE 24
#elif defined(QJS_SHAPE32) && QJS_SHAPE32
#define QJS_SHAPE_CLASS_ID_OFFSET 34
#define QJS_OBJECT_DATA_OFFSET 8
#define QJS_OBJECT_SIZE 32
#elif UINTPTR_MAX > UINT32_MAX
#define QJS_OBJECT_CLASS_ID_OFFSET 2
#define QJS_OBJECT_DATA_OFFSET 16
#define QJS_OBJECT_SIZE 40
#else
#define QJS_OBJECT_CLASS_ID_OFFSET 2
#define QJS_OBJECT_DATA_OFFSET 16
#define QJS_OBJECT_SIZE 40
#endif

static inline bool qjs_is_object(JSValueConst v)
{
#if QJS_NAN_BOXING64
    return ((uint64_t)v >> 48) == 0;
#else
    return JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT;
#endif
}
static inline unsigned qjs_class_id(JSValueConst obj)
{
#if defined(QJS_HEAD8) && QJS_HEAD8
    const uintptr_t shape = ((const uint32_t *)(uintptr_t)obj)[-2] & 0x0fffffe0u;

    return *(const uint16_t *)(shape + QJS_SHAPE_CLASS_ID_OFFSET);
#elif defined(QJS_SHAPE32) && QJS_SHAPE32
    const uintptr_t shape = ((const uint32_t *)JS_VALUE_GET_PTR(obj))[1];

    return *(const uint16_t *)(shape + QJS_SHAPE_CLASS_ID_OFFSET);
#else
    return *(const uint16_t *)((const char *)JS_VALUE_GET_PTR(obj) + QJS_OBJECT_CLASS_ID_OFFSET);
#endif
}
/* An object with internal fields. */
static inline bool qjs_is_host_object(JSValueConst v)
{
    unsigned id;

    if (!qjs_is_object(v))
        return false;
    id = qjs_class_id(v);
    return id == QJS_CLASS_HOST || id == QJS_CLASS_HOST_EXOTIC ||
        id == QJS_CLASS_HOST_CALLABLE || id == QJS_CLASS_HOST_CALLABLE_EXOTIC;
}

struct QJSInterceptors;

/* Identity of a template. Never moves; lives until the runtime is freed once an
   object or function was made from it. */
typedef struct QJSHostTemplate {
    uint32_t depth;                               /* number of ancestors */
    int32_t n_fields;
    const struct QJSHostTemplate *const *chain;   /* chain[depth] is itself */
    const struct QJSInterceptors *interceptors;   /* or NULL */
    void *host;                                   /* the host's own record */
    /* Makes the objects callable: typeof is "function", and a call or `new`
       runs it with the object as `this` (new.target undefined for a call). NULL:
       not callable. `call->data` is counted by the owner of the template. */
    const struct QJSHostFn *call;
} QJSHostTemplate;

/* Memory of an object with internal fields:
     QJS_OBJECT_DATA_OFFSET + 0   info: bits 0-7 number of fields, 8-15 value
                                  bits of fields 0-7, 16-63 wrapped pointer
     + 8, + 16                    fields 0 and 1
     + 24 ...                     fields 2 and up
     then                         const QJSHostTemplate *
     then, with n_fields > 8      value bits of all fields, one word per 64
   A field takes as much as a JSValue: the offsets are those of one word.
   All fields start as undefined with their value bit clear. A field whose bit
   is set holds a counted value that the collector marks. At most 255 fields.
   The object is never in the nursery, so its address does not change. */
JS_EXTERN JSValue JS_NewHostObject(JSContext *ctx, const QJSHostTemplate *t,
                                   JSValueConst proto);
/* Changes a field and its value bit, and frees what was there. */
JS_EXTERN void JS_SetHostFieldValue(JSContext *ctx, JSValueConst obj, int i,
                                    JSValue v);
JS_EXTERN void JS_SetHostFieldPointer(JSContext *ctx, JSValueConst obj, int i,
                                      void *p);
static inline const QJSHostTemplate *qjs_host_template(JSValueConst obj)
{
    const char *data = (const char *)JS_VALUE_GET_PTR(obj) + QJS_OBJECT_DATA_OFFSET;
    unsigned n = (unsigned)(*(const uint64_t *)data & 0xff);
    return *(const QJSHostTemplate *const *)(data + 8 + sizeof(JSValue) * (n > 2 ? n : 2));
}

/* A QJS_CLASS_HOST_DATA object: data word 0 is `payload`, words 1 and 2 are the
   host's. proto may be JS_NULL. */
JS_EXTERN JSValue JS_NewHostData(JSContext *ctx, void *payload,
                                 JSValueConst proto);

typedef struct QJSHostHooks {
    /* For the classes 96 to 98, 100 and 101. They run inside a collection: they
       may not call the engine except JS_FreeValueRT, JS_MarkValue and
       js_free_rt, and may not touch slots. The object's class data is still
       readable. The engine itself frees and marks fields with a value bit. */
    void (*finalize)(JSRuntime *rt, JSValueConst obj, int class_id);
    void (*mark)(JSRuntime *rt, JSValueConst obj, int class_id,
                 JS_MarkFunc *mark_func);
} QJSHostHooks;
JS_EXTERN void JS_SetHostHooks(JSRuntime *rt, const QJSHostHooks *hooks);

/* Interceptors. Each hook is asked before the object's own properties and may
   be NULL. Common results: 0 = not handled, go on as for an ordinary object;
   1 = handled; -1 = exception; for set and define also 2 = handled and refused,
   with the effect of a refused write or definition on an ordinary object: a
   TypeError in strict code or Object.defineProperty, false from Reflect. These
   run user code. The value in *out of `get`, and the values in *out of
   `descriptor`, are new references that the engine frees. */
typedef struct QJSInterceptors {
    int (*get)(JSContext *ctx, JSValueConst holder, JSAtom name,
               JSValueConst receiver, JSValue *out);
    int (*set)(JSContext *ctx, JSValueConst holder, JSAtom name,
               JSValueConst value, JSValueConst receiver, bool strict);
    /* *flags: JS_PROP_WRITABLE | JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE */
    int (*query)(JSContext *ctx, JSValueConst holder, JSAtom name, int *flags);
    int (*descriptor)(JSContext *ctx, JSValueConst holder, JSAtom name,
                      JSPropertyDescriptor *out);
    /* flags with JS_PROP_HAS_*, as for JS_DefineProperty. JS_PROP_THROW is set
       when a refusal will throw. */
    int (*define)(JSContext *ctx, JSValueConst holder, JSAtom name,
                  JSValueConst value, JSValueConst getter, JSValueConst setter,
                  int flags);
    /* 1 = deleted, 2 = refused */
    int (*remove)(JSContext *ctx, JSValueConst holder, JSAtom name, bool strict);
    /* Names in addition to the ordinary ones; js_malloc'ed, atoms owned. Here
       is_enumerable counts: Object.keys and for-in leave out a name without it,
       Object.getOwnPropertyNames does not. */
    int (*names)(JSContext *ctx, JSValueConst holder, JSPropertyEnum **tab,
                 uint32_t *len);
} QJSInterceptors;

/* The same operations with every interceptor in the chain left out.
   JS_GetRealProperty: 1 found, 0 not found, -1. `flags` may be NULL; they have
   JS_PROP_GETSET for an accessor. `out` may be NULL: no getter is called. */
JS_EXTERN int JS_GetRealProperty(JSContext *ctx, JSValueConst obj, JSAtom name,
                                 JSValue *out, int *flags);
JS_EXTERN int JS_GetRealOwnProperty(JSContext *ctx, JSPropertyDescriptor *desc,
                                    JSValueConst obj, JSAtom name);
JS_EXTERN int JS_DefineRealProperty(JSContext *ctx, JSValueConst obj,
                                    JSAtom name, JSValueConst value,
                                    JSValueConst getter, JSValueConst setter,
                                    int flags);
/* 1 = deleted or absent, 0 = refused */
JS_EXTERN int JS_DeleteRealProperty(JSContext *ctx, JSValueConst obj,
                                    JSAtom name);
/* With a private symbol, the own-property functions above work on a proxy
   itself and run none of its traps. */

/* As JS_SetProperty in sloppy code: 1 set, 0 refused without an exception, -1.
   They run user code. */
JS_EXTERN int JS_SetPropertySloppy(JSContext *ctx, JSValueConst obj, JSAtom name,
                                   JSValue v);
JS_EXTERN int JS_SetIndexSloppy(JSContext *ctx, JSValueConst obj, uint32_t index,
                                JSValue v);

/* ---- Host functions -------------------------------------------------------- */

/* What the callback gets, on the C stack. */
typedef struct QJSHostCall {
    JSValue *implicit;     /* two slots, without counts as all: [0] the result, [1] new.target */
    JSValue *argv;         /* argv[-1] is `this` */
    uint64_t argc;
    void *host_state;      /* the QJSHostState */
    JSValue *data;
} QJSHostCall;
typedef void QJSHostCallback(const QJSHostCall *info);

typedef enum QJSFastType {
    QJS_FAST_VOID, QJS_FAST_BOOL, QJS_FAST_UINT8, QJS_FAST_INT32,
    QJS_FAST_UINT32, QJS_FAST_INT64, QJS_FAST_UINT64, QJS_FAST_FLOAT32,
    QJS_FAST_FLOAT64, QJS_FAST_POINTER, QJS_FAST_VALUE,
    QJS_FAST_ONE_BYTE_STRING,  /* const struct { const char *data; uint32_t length; } & */
    QJS_FAST_OPTIONS,          /* QJSFastOptions &, always the last */
} QJSFastType;

typedef struct QJSFastOptions {
    void *host_state;
    JSValue *data;
} QJSFastOptions;

/* A second way into a function, with C types. Compiled code takes it when the
   arguments have the types without a conversion. It may not run JS, throw, make
   objects or change any; what it may change is bytes of buffers. A QJS_FAST_VALUE
   is the address of the value, as a handle is; the first argument is one, the
   receiver, and the entry does not write there. Of the QJSHostState, `ctx` and
   `ctx_slot` are as for the callback; `native_frame` does not know of the call,
   and the entry leaves `top` as it found it. Any number of arguments up to 34 is
   good, with the receiver and the options. A pointer as the result becomes a new
   object of JS_NewHostData without a prototype, or null when it is NULL; `null` as
   an argument goes to the callback. With int64_as_bigint the 64-bit integers are
   BigInts, both ways; one that does not fit goes to the callback, too. Code
   compiled ahead of time uses the entry that the function has when it runs, if
   that has the types of the one it was compiled for. Compiled code does not use an
   entry with a value or string as the result. */

typedef struct QJSFastFn {
    const void *address;
    uint8_t result;            /* QJSFastType */
    uint8_t n_args;            /* with the receiver and the options */
    bool int64_as_bigint;
    const uint8_t *args;       /* QJSFastType */
} QJSFastFn;

typedef struct QJSHostFn {
    QJSHostCallback *cb;               /* NULL: does nothing, returns undefined */
    JSValue data;                      /* counted by `owner` */
    const QJSFastFn *fast;
    uint32_t n_fast;
    const QJSHostTemplate *receiver;   /* of the Signature, or NULL; a wrong
                                          receiver throws "Illegal invocation" */
    const QJSHostTemplate *instance;   /* for `new`; NULL: not a constructor */
    /* For instances with properties or accessors of their own. NULL: the engine
       calls JS_NewHostObject with the prototype of new.target. */
    JSValue (*instantiate)(JSContext *ctx, const struct QJSHostFn *fn,
                           JSValueConst new_target);
} QJSHostFn;

/* The function object holds one count of `owner`, the QJS_CLASS_HOST_DATA
   object whose payload holds `fn`, and marks only that. It belongs to `ctx`, and
   the engine switches to it for the call. Without `prototype` property. */
JS_EXTERN JSValue JS_NewHostFunction(JSContext *ctx, const QJSHostFn *fn,
                                     JSValueConst owner, JSAtom name,
                                     int length);

/* As JS_Call and JS_CallConstructor2. `argv` lies in the host's slots, argv[-1]
   is `this`, and the callee may assign to argv[0..argc). Runs user code. */
JS_EXTERN JSValue JS_CallFromHost(JSContext *ctx, JSValueConst func, int argc,
                                  JSValue *argv);
JS_EXTERN JSValue JS_ConstructFromHost(JSContext *ctx, JSValueConst func,
                                       JSValueConst new_target, int argc,
                                       JSValue *argv);

/* ---- What a value is ------------------------------------- */

typedef enum QJSKind {
    QJS_KIND_NONE = 0,         /* not an object */
    QJS_KIND_OBJECT,           /* nothing special */
    QJS_KIND_ARRAY, QJS_KIND_FUNCTION, QJS_KIND_ASYNC_FUNCTION,
    QJS_KIND_GENERATOR_FUNCTION, QJS_KIND_ASYNC_GENERATOR_FUNCTION,
    QJS_KIND_GENERATOR, QJS_KIND_ARGUMENTS, QJS_KIND_ERROR, QJS_KIND_DATE,
    QJS_KIND_REGEXP, QJS_KIND_BOOLEAN, QJS_KIND_NUMBER, QJS_KIND_STRING,
    QJS_KIND_SYMBOL, QJS_KIND_BIGINT, QJS_KIND_MAP, QJS_KIND_SET,
    QJS_KIND_MAP_ITERATOR, QJS_KIND_SET_ITERATOR, QJS_KIND_WEAK_MAP,
    QJS_KIND_WEAK_SET, QJS_KIND_WEAK_REF, QJS_KIND_PROMISE, QJS_KIND_PROXY,
    QJS_KIND_ARRAY_BUFFER, QJS_KIND_SHARED_ARRAY_BUFFER, QJS_KIND_TYPED_ARRAY,
    QJS_KIND_DATA_VIEW, QJS_KIND_MODULE_NAMESPACE, QJS_KIND_WASM_MODULE,
    QJS_KIND_WASM_INSTANCE, QJS_KIND_WASM_MEMORY, QJS_KIND_HOST,
    QJS_KIND_HOST_DATA,
} QJSKind;
/* Not a safepoint. */
JS_EXTERN QJSKind JS_GetKind(JSValueConst v);
/* False for a plain object and for one of the host's; also for no object. */
JS_EXTERN bool JS_HasOwnClass(JSValueConst v);
/* True for an Array that has a plain value for each index below its length: no
   holes, no getters. False also when that would take long to find out, and for
   a proxy of an array. Says nothing about properties with other names. Runs no
   user code and allocates nothing. Not a safepoint. */
JS_EXTERN bool JS_IsDenseArray(JSValueConst v);

/* The context whose function made the object. Not a safepoint. */
JS_EXTERN JSContext *JS_GetObjectContext(JSValueConst obj);
/* 1 to 2^30-1, the same for the life of the object, symbol or string text. */
JS_EXTERN int JS_GetIdentityHash(JSContext *ctx, JSValueConst v);
/* The name of the class or function the object was made with, as far as that is
   known without running user code; "Object" otherwise. */
JS_EXTERN JSValue JS_GetConstructorName(JSContext *ctx, JSValueConst obj);
/* Contents of a map, set, weak map, weak set or an iterator of one, as an
   array. JS_UNDEFINED for anything else. */
JS_EXTERN JSValue JS_PreviewEntries(JSContext *ctx, JSValueConst obj,
                                    bool *is_key_value);

/* Made on first read: `make` runs once, and its result becomes an ordinary
   data property with `flags`. The property marks `data`. */
typedef JSValue QJSLazyFunc(JSContext *ctx, JSValueConst obj, JSAtom name,
                            JSValueConst data, void *opaque);
JS_EXTERN int JS_DefineLazyProperty(JSContext *ctx, JSValueConst obj,
                                    JSAtom name, QJSLazyFunc *make,
                                    JSValue data, void *opaque, int flags);
/* Looks like a data property to JS; reads and writes call the functions. With
   set == NULL a write replaces it by an ordinary data property. The setter
   returns 1, or -1 with an exception. Freezing the object or defining the
   property again changes only what the definition names: the value still comes
   from `get`, and one that the definition gives goes to `set`. */
typedef int QJSDataSetter(JSContext *ctx, JSValueConst obj, JSAtom name,
                          JSValueConst value, JSValueConst data, void *opaque);
JS_EXTERN int JS_DefineNativeDataProperty(JSContext *ctx, JSValueConst obj,
                                          JSAtom name, QJSLazyFunc *get,
                                          QJSDataSetter *set, JSValue data,
                                          void *opaque, int flags);

/* ---- Strings, symbols, big integers ------------------------------------ */

/* Not safepoints. */
JS_EXTERN uint32_t JS_StringLength(JSValueConst str);
JS_EXTERN bool JS_StringIsWide(JSValueConst str);
/* Characters, uint8_t (Latin-1) or uint16_t, flat. They stay in place while a
   slot or a count holds `str`. NULL only when memory is short. */
JS_EXTERN const void *JS_FlatString(JSContext *ctx, JSValueConst str,
                                    uint32_t *len, bool *wide);
JS_EXTERN JSValue JS_NewStringLatin1(JSContext *ctx, const uint8_t *chars,
                                     size_t len);
/* The caller fills *chars before the next safepoint. */
JS_EXTERN JSValue JS_NewStringUninitialized(JSContext *ctx, size_t len,
                                            bool wide, void **chars);
JS_EXTERN JSValue JS_ConcatStrings(JSContext *ctx, JSValueConst a,
                                   JSValueConst b);
/* The one string with this text. Its atom is found with one load, see
   qjs_atom_of. A text that is an array index gives an ordinary string. */
JS_EXTERN JSValue JS_InternString(JSContext *ctx, JSValue str);
/* The atom that a string or a symbol is, borrowed, or 0 if it is none. */
static inline JSAtom qjs_atom_of(JSValueConst v)
{
    const uint32_t *w = (const uint32_t *)JS_VALUE_GET_PTR(v);
    int tag = JS_VALUE_GET_TAG(v);

    if (tag != JS_TAG_STRING && tag != JS_TAG_SYMBOL)
        return 0;
    switch (w[1] >> 30) {
    case 0: return 0;
    case 3: return w[2]; /* a symbol; the word after it is for weak references */
    default: return w[3 + (sizeof(void *) == 8)];
    }
}
/* Atom of any property key (string, symbol, number): owned. */
JS_EXTERN JSAtom JS_KeyToAtom(JSContext *ctx, JSValueConst key);

JS_EXTERN JSValue JS_NewSymbolValue(JSContext *ctx, JSValueConst description,
                                    bool is_private);
JS_EXTERN bool JS_IsPrivateSymbol(JSValueConst v);  /* not a safepoint */
JS_EXTERN JSValue JS_SymbolFor(JSContext *ctx, JSValueConst key);
JS_EXTERN JSValue JS_GetSymbolDescription(JSContext *ctx, JSValueConst symbol);
/* name: "iterator", "asyncIterator", "dispose", ... */
JS_EXTERN JSValue JS_GetWellKnownSymbol(JSContext *ctx, const char *name);

/* Sign and magnitude, least significant word first. */
JS_EXTERN JSValue JS_NewBigIntWords(JSContext *ctx, bool negative, int count,
                                    const uint64_t *words);
JS_EXTERN int JS_BigIntWordCount(JSValueConst v);  /* not a safepoint */
JS_EXTERN void JS_GetBigIntWords(JSValueConst v, bool *negative, int count,
                                 uint64_t *words); /* not a safepoint */
/* Low 64 bits. *lossless may be NULL. Not a safepoint. */
JS_EXTERN uint64_t JS_BigIntLow64(JSValueConst v, bool is_signed,
                                  bool *lossless);

/* ---- Scripts --------------------------------------------------------------- */

typedef struct QJSSource {
    const char *text;          /* UTF-8, text[len] == 0 */
    size_t len;
    /* Called once with `text`, also on failure. NULL: the text is copied. */
    JSFreeBytecodeFunc *free_func;
    void *free_opaque;
    JSValueConst name;         /* any value; undefined: none */
    JSValueConst source_map_url;
    JSValueConst host_data;    /* given to the dynamic import hook */
    int line_offset;           /* 0-based, of the first character */
    int column_offset;
    uint32_t host_hash;        /* kept in the script record, not looked at */
} QJSSource;

/* Code that JS_WriteCode made. It is used if it fits the source, the flags and
   the engine, else `rejected` is set and the source is compiled. */
typedef struct QJSCode { const uint8_t *data; size_t len; bool rejected; } QJSCode;

/* Results are JS_TAG_FUNCTION_BYTECODE, tied to no context: JS_RunScript runs one
   in every context of the runtime, as often as the host wants. */
JS_EXTERN JSValue JS_CompileScript(JSContext *ctx, const QJSSource *src,
                                   QJSCode *code, int eval_flags);
/* Instantiates in ctx and runs. Runs user code. */
JS_EXTERN JSValue JS_RunScript(JSContext *ctx, JSValueConst script);
/* A function object of ctx with these parameters, not bytecode. `scopes` are
   objects whose properties are visible to the code, as with nested `with`. */
JS_EXTERN JSValue JS_CompileFunctionWithParams(
    JSContext *ctx, const QJSSource *src, QJSCode *code, int n_params,
    const JSAtom *params, int n_scopes, JSValueConst *scopes, int eval_flags);
/* JS_TAG_MODULE */
JS_EXTERN JSValue JS_CompileModule(JSContext *ctx, const QJSSource *src,
                                   QJSCode *code, int eval_flags);
/* Bytecode of a script, function or module, js_malloc'ed. With line numbers and
   without the source text: JS_Compile* takes that from `src` when it gets the
   bytecode back in `code`. */
JS_EXTERN uint8_t *JS_WriteCode(JSContext *ctx, size_t *len, JSValueConst v);

typedef struct QJSScriptInfo {     /* borrowed, valid while the script lives */
    int id;
    JSValueConst name, source_url, source_map_url, host_data;
    int line_offset, column_offset;
    uint32_t host_hash;
    bool is_module;
} QJSScriptInfo;
/* As JS_ReadObject for the bytecode of a script that comes without its text. Its
   functions belong to a script of their own, called `name`. */
JS_EXTERN JSValue JS_ReadScript(JSContext *ctx, const uint8_t *data, size_t len,
                                int flags, const char *name);
/* Of a script, module, or function. False if it has none. Not a safepoint. */
JS_EXTERN bool JS_GetScriptInfo(JSContext *ctx, JSValueConst v,
                                QJSScriptInfo *out);

/* import(): returns a promise. phase: 0 source, 1 evaluation, 2 defer. */
typedef JSValue QJSImportHook(JSContext *ctx, const QJSScriptInfo *importer,
                              JSValueConst specifier, int phase,
                              JSValueConst attributes, void *opaque);
typedef void QJSImportMetaHook(JSContext *ctx, JSModuleDef *m,
                               JSValueConst meta, void *opaque);
JS_EXTERN void JS_SetImportHooks(JSRuntime *rt, QJSImportHook *import,
                                 QJSImportMetaHook *meta, void *opaque);

/* eval() and Function(): 1 allowed (*replacement may be set to an owned string
   that takes the place of the source), 0 refused with an EvalError, -1
   exception. is_code_like: the source is no string, but may become one. */
typedef int QJSCodegenHook(JSContext *ctx, JSValueConst source,
                           bool is_code_like, JSValue *replacement,
                           void *opaque);
JS_EXTERN void JS_SetCodegenHook(JSRuntime *rt, QJSCodegenHook *hook,
                                 void *opaque);

/* ---- Modules --------------------------------------------------------------- */

typedef struct QJSModuleRequest {  /* borrowed from the module */
    JSValueConst specifier;
    int phase;
    int n_attributes;              /* key, value, ... : 2 * n strings */
    const JSValue *attributes;
    int position;                  /* offset in the source */
    int line, column;              /* 0-based */
} QJSModuleRequest;
JS_EXTERN int JS_ModuleRequestCount(JSModuleDef *m);
JS_EXTERN void JS_GetModuleRequest(JSModuleDef *m, int i, QJSModuleRequest *out);

/* What a request with the phase 0 gives. The resolve hook calls this and returns
   the module that asks. */
JS_EXTERN void JS_SetModuleRequestSource(JSContext *ctx, JSModuleDef *m, int i,
                                         JSValueConst source);

/* Returns the module for a request, or NULL with an exception. */
typedef JSModuleDef *QJSResolveHook(JSContext *ctx, JSModuleDef *referrer,
                                    int request, void *opaque);
JS_EXTERN int JS_LinkModule(JSContext *ctx, JSModuleDef *m,
                            QJSResolveHook *resolve, void *opaque);
/* Always a promise when it succeeds. Runs user code. */
JS_EXTERN JSValue JS_EvaluateModule(JSContext *ctx, JSModuleDef *m);

typedef enum QJSModuleStatus {
    QJS_MODULE_UNINSTANTIATED, QJS_MODULE_INSTANTIATING,
    QJS_MODULE_INSTANTIATED, QJS_MODULE_EVALUATING, QJS_MODULE_EVALUATED,
    QJS_MODULE_ERRORED,
} QJSModuleStatus;
JS_EXTERN QJSModuleStatus JS_GetModuleStatus(JSModuleDef *m);
JS_EXTERN JSValue JS_GetModuleError(JSContext *ctx, JSModuleDef *m);
JS_EXTERN bool JS_ModuleHasTopLevelAwait(JSModuleDef *m);
JS_EXTERN bool JS_ModuleGraphIsAsync(JSModuleDef *m);   /* after linking */
/* Modules whose top-level await never settled. *mods is js_malloc'ed; the
   modules are borrowed, places are 0-based. */
typedef struct QJSStalled { JSModuleDef *module; int line, column; } QJSStalled;
JS_EXTERN int JS_GetStalledAwaits(JSContext *ctx, JSModuleDef *m,
                                  QJSStalled **out);

/* The steps return a value or a promise. */
typedef JSValue QJSSyntheticSteps(JSContext *ctx, JSModuleDef *m, void *opaque);
JS_EXTERN JSValue JS_NewSyntheticModule(JSContext *ctx, JSValueConst name,
                                        int n_exports, const JSAtom *exports,
                                        QJSSyntheticSteps *steps, void *opaque);
JS_EXTERN int JS_SetSyntheticExport(JSContext *ctx, JSModuleDef *m, JSAtom name,
                                    JSValue v);

/* ---- Jobs and promises ----------------------------------------------------- */

typedef struct QJSJobQueue QJSJobQueue;
/* The runtime has one queue from the start; NULL means that one. */
JS_EXTERN QJSJobQueue *JS_NewJobQueue(JSRuntime *rt);
JS_EXTERN void JS_FreeJobQueue(JSRuntime *rt, QJSJobQueue *q);
JS_EXTERN void JS_SetContextJobQueue(JSContext *ctx, QJSJobQueue *q);
/* The callbacks of FinalizationRegistry go to `q`, for JS_RunJobs(). `wake` is
   called in a collection, when the first one enters an empty queue: it may only
   arrange for that call. */
JS_EXTERN void JS_SetFinalizerQueue(JSRuntime *rt, QJSJobQueue *q,
                                    void (*wake)(JSRuntime *rt, void *opaque),
                                    void *opaque);
/* Runs a full collection, then gives the objects for which `wanted` is true:
   their number, and *out, which free() releases after each value. -1: threw. */
JS_EXTERN int JS_FindObjects(JSContext *ctx,
                             bool (*wanted)(void *opaque, JSValueConst obj),
                             void *opaque, JSValue **out);
/* For a debugger that comes later than the code: tells of all scripts that have
   a text, as if they were compiled in `ctx`. */
JS_EXTERN void JS_TellOfScripts(JSContext *ctx, JSDebugScriptFunc *tell,
                                void *opaque);
/* Compiles a script again, with a call of the trace handler at each statement,
   and gives the new code to those of its functions in `ctx` that do not run now
   and have none. The JSDebugScriptFunc hears of it once more, by its number.
   Returns the places as JS_GetDebugStops() does, or -1: there is no such
   script, it has no text, or no trace handler is there. Runs a full
   collection. */
JS_EXTERN int JS_AddScriptStops(JSContext *ctx, int script_id,
                                JSDebugStop **stops);
/* Calls func with no arguments, in its own context. */
JS_EXTERN int JS_EnqueueFunction(JSContext *ctx, QJSJobQueue *q,
                                 JSValueConst func);
JS_EXTERN int JS_EnqueueCallback(JSContext *ctx, QJSJobQueue *q,
                                 void (*cb)(void *), void *opaque);
/* An exception that a job threw (consumed); promise jobs throw none. */
typedef void QJSJobErrorHook(JSContext *ctx, JSValue error, void *opaque);
/* Gets what a function of JS_SetPromiseHooks threw; without it that is lost. */
JS_EXTERN void JS_SetPromiseHookErrorHook(JSRuntime *rt, QJSJobErrorHook *hook,
                                          void *opaque);
/* Runs until the queue is empty. -1: execution was terminated and the queue
   cleared. Runs user code. */
JS_EXTERN int JS_RunJobs(JSRuntime *rt, QJSJobQueue *q, QJSJobErrorHook *hook,
                         void *opaque);

/* A value of the host, undefined at first. Each promise job runs with the one
   that was set when the job's reaction was made. */
JS_EXTERN JSValueConst JS_GetContinuationData(JSRuntime *rt);
JS_EXTERN void JS_SetContinuationData(JSRuntime *rt, JSValue v);

/* init, before, after, resolve; undefined: none */
JS_EXTERN void JS_SetContextPromiseHooks(JSContext *ctx, JSValueConst hooks[4]);

/* A pending promise without resolving functions. */
JS_EXTERN JSValue JS_NewPendingPromise(JSContext *ctx);
/* What its resolving function would do; nothing if it is settled or already
   follows another promise. Can run user code (a "then" getter). */
JS_EXTERN int JS_SettlePromise(JSContext *ctx, JSValueConst promise,
                               JSValueConst value, bool reject);

typedef enum QJSPromiseEvent {
    QJS_REJECT_WITH_NO_HANDLER = 0,
    QJS_HANDLER_ADDED_AFTER_REJECT = 1,
    QJS_REJECT_AFTER_RESOLVED = 2,
    QJS_RESOLVE_AFTER_RESOLVED = 3,
} QJSPromiseEvent;
typedef void QJSRejectHook(JSContext *ctx, JSValueConst promise,
                           QJSPromiseEvent event, JSValueConst value,
                           void *opaque);
JS_EXTERN void JS_SetPromiseRejectHook(JSRuntime *rt, QJSRejectHook *hook,
                                       void *opaque);

/* ---- Errors ---------------------------------------------------------------- */

typedef struct QJSFrame {
    JSValue function_name, script_name, source_url;  /* strings or undefined */
    int script_id;
    int line, column;          /* 1-based, 0: unknown */
    bool is_eval, is_constructor, is_wasm, is_user_code, is_native, is_async;
} QJSFrame;
/* js_malloc'ed; free with JS_FreeFrames. */
JS_EXTERN int JS_CaptureFrames(JSContext *ctx, int max, QJSFrame **out);
/* Frames kept when `error` was made; 0 if there are none. */
JS_EXTERN int JS_GetErrorFrames(JSContext *ctx, JSValueConst error,
                                QJSFrame **out);
JS_EXTERN void JS_FreeFrames(JSContext *ctx, QJSFrame *frames, int n);
/* Defines `stack`, as Error.captureStackTrace(obj). May run user code. */
JS_EXTERN int JS_CaptureStackTrace(JSContext *ctx, JSValueConst obj);
JS_EXTERN void JS_SetStackTraceLimit(JSContext *ctx, int limit);

/* Makes the value of error.stack, from an array of CallSite objects. */
typedef JSValue QJSPrepareStackHook(JSContext *ctx, JSValueConst error,
                                    JSValueConst sites, void *opaque);
JS_EXTERN void JS_SetPrepareStackHook(JSRuntime *rt, QJSPrepareStackHook *hook,
                                      void *opaque);

/* Where `error` was thrown, also after JS_GetException took it. The engine keeps
   the place with an error object. For any other value it remembers only the last
   one thrown, until the next throw. False: not known, and *out is unchanged. */
typedef struct QJSPlace {
    QJSScriptInfo script;
    int line;                  /* 1-based, 0: unknown */
    int start_column, end_column;  /* 0-based */
    JSValue source_line;       /* owned, string or undefined */
} QJSPlace;
JS_EXTERN bool JS_GetThrowPlace(JSContext *ctx, JSValueConst error,
                                QJSPlace *out);
/* From now on keep the frames of a throw of any value, for JS_GetErrorFrames():
   an error has its own. It costs time at every such throw. */
JS_EXTERN void JS_SetKeepThrownFrames(JSRuntime *rt, bool on);
/* The place where the code that runs now is. */
JS_EXTERN bool JS_GetCurrentPlace(JSContext *ctx, QJSPlace *out);
/* The place of the first frame that the error has, or that
   Error.captureStackTrace() gave the object. */
JS_EXTERN bool JS_GetErrorPlace(JSContext *ctx, JSValueConst error,
                                QJSPlace *out);

/* ---- Contexts -------------------------------------------------------------- */

/* As JS_NewContext, with a global object made from `t` (NULL: an ordinary one).
   With interceptors, code of this context uses no cache for global variables.
   The global object's prototype is a new Object.prototype-based object. */
JS_EXTERN JSContext *JS_NewContextWithGlobal(JSRuntime *rt,
                                             const QJSHostTemplate *t);

/* For mark functions of host data that holds a count of a context. */
JS_EXTERN void JS_MarkContext(JSRuntime *rt, JSContext *ctx,
                              JS_MarkFunc *mark_func);

/* ---- Other threads --------------------------------------------------------- */

/* From any thread. fn runs on the runtime's thread at the next check, also
   while Atomics.wait sleeps. */
JS_EXTERN void JS_RequestInterrupt(JSRuntime *rt,
                                   void (*fn)(JSContext *ctx, void *opaque),
                                   void *opaque);
/* From any thread: asks for a termination. The runtime's thread raises it at the
   next check, on entry to JS too, as an exception that JS cannot catch; with no
   JS running the request waits. It wakes Atomics.wait. */
JS_EXTERN void JS_TerminateExecution(JSRuntime *rt);
/* Runtimes made from now on list their compiled code in `dir`/perf-PID.map, which
   the program `perf` reads. `dir` is kept. NULL: no more. */
JS_EXTERN void JS_SetJITPerfMap(const char *dir);
/* Whether the parser takes V8's `%Name(...)`. Only what programs for V8 use as hints or
   to look at a value is there; for all runtimes, for what is compiled from now on. */
JS_EXTERN void JS_SetNativesSyntax(bool on);
/* True while a termination is raised, not for a request. It stays raised when
   JS_GetException takes the exception: every return from the host into JS throws
   it again, and no JS starts, until one of the two calls below. */
JS_EXTERN bool JS_IsTerminating(JSRuntime *rt);
/* Drops the request. On the runtime's thread it also ends a raised termination
   and drops its exception if that is still pending. */
JS_EXTERN void JS_CancelTerminate(JSRuntime *rt);
/* On the runtime's thread, by the host, when no JS frame is left: ends a raised
   termination as above, but keeps a request that came after it was raised. */
JS_EXTERN void JS_EndTermination(JSRuntime *rt);
/* The runtime may now be used from the calling thread only. */
JS_EXTERN void JS_SetOwnerThread(JSRuntime *rt);

/* Atomics.waitAsync, in quickjs.h since it needs no part of this interface:
   JS_SetAsyncWaitWake: what any thread calls when it notified a promise of the
   runtime; JS_SettleAsyncWaits: settles what is due, on the runtime's thread, also
   while a termination is raised; JS_NextAsyncWait: when the next timeout is. A
   promise keeps its context and its buffer until it is settled. JS_FreeRuntime
   drops those that still wait. */

/* ---- Weak cells ------------------------------------------------------------ */

/* Starts with the value, so that it can take the place of a slot. */
typedef struct QJSWeakCell {
    JSValue value;             /* uncounted; JS_UNINITIALIZED once dead */
    uint64_t host_bits;        /* the host's; the engine leaves it alone */
    void *fields[2];           /* fields 0 and 1 of a host object that died */
    void *engine[2];
} QJSWeakCell;
/* `obj` must be an object or a symbol. It
   leaves the nursery. */
JS_EXTERN int JS_WeakCellInit(JSContext *ctx, QJSWeakCell *cell,
                              JSValueConst obj);
JS_EXTERN void JS_WeakCellClear(JSRuntime *rt, QJSWeakCell *cell);
/* Called inside a collection, with the same limits as QJSHostHooks, once per
   cell; the engine does not know the cell any more afterwards. With
   JS_SetGCPieces the object may be freed, and its finalizer run, in a later
   piece. */
typedef void QJSDeathHook(JSRuntime *rt, QJSWeakCell *cell);
JS_EXTERN void JS_SetDeathHook(JSRuntime *rt, QJSDeathHook *hook);
/* Called once, before the callback of the next host function runs, with that
   function's frame in place. It may use the API but runs no script and leaves
   no exception. May be set in a death hook. NULL takes it back. */
typedef void QJSBeforeHostCall(JSRuntime *rt);
JS_EXTERN void JS_SetBeforeHostCall(JSRuntime *rt, QJSBeforeHostCall *hook);

/* ---- Memory ---------------------------------------------------------------- */

/* Collections in pieces (JS_SetGCPieces) that have ended since the last call. */
typedef struct QJSCollected {
    uint32_t count;            /* how many there were */
    bool full;                 /* one of them searched the whole heap, the others only what became old of late */
    uint64_t began;            /* when the first one began: ns of the system's monotonic clock */
    uint64_t took;             /* how long their pieces took together, in ns */
} QJSCollected;

typedef struct QJSGCHooks {
    /* Before and after a collection that looks for cycles in one stop, not in
       it: they may use slots, but not run JS. */
    void (*begin)(JSRuntime *rt, void *opaque);
    void (*end)(JSRuntime *rt, void *opaque);
    /* Returns the new limit in bytes; the same or less: out of memory. */
    size_t (*near_limit)(JSRuntime *rt, size_t limit, void *opaque);
    void (*out_of_memory)(JSRuntime *rt, void *opaque);
    void *opaque;
    /* After collections in pieces, for which begin and end are not called: at the
       next check of the code that runs, or at the end of JS_RunGCPieces. It may
       run JS. */
    void (*collected)(JSRuntime *rt, const QJSCollected *c, void *opaque);
} QJSGCHooks;
JS_EXTERN void JS_SetGCHooks(JSRuntime *rt, const QJSGCHooks *hooks);
/* Returns the new total. Counts towards the next collection. */
JS_EXTERN int64_t JS_AdjustExternalMemory(JSRuntime *rt, int64_t change);
/* The bytes of the buffers that programs made, a part of JS_GetMallocSize. */
JS_EXTERN size_t JS_GetBufferBytes(JSRuntime *rt);
/* The name of the local time zone at `ms`, for Date's strings: writes UTF-8 to
   `out` and returns its length, 0 for none. */
typedef size_t QJSZoneNameHook(double ms, char *out, size_t size);
JS_EXTERN void JS_SetZoneNameHook(JSRuntime *rt, QJSZoneNameHook *hook);
/* For a host that makes some of the global object's properties only when they are needed: called when a program asks whether the global object has an
   own property (hasOwnProperty, getOwnPropertyDescriptor and the like) that it doesn't have. It may define that one and return 1; else 0, or -1 with an
   exception. Lists of all properties don't ask. */
typedef int QJSGlobalNameHook(JSContext *ctx, JSAtom name);
JS_EXTERN void JS_SetGlobalNameHook(JSRuntime *rt, QJSGlobalNameHook *hook);
/* The local time zone is another one now. */
JS_EXTERN void JS_TimeZoneChanged(JSRuntime *rt);
/* Gives spare nursery chunks and free pages back. Empty JS stack. The program pays for each page again when it uses it the next time: call this when the
   process has grown by much or comes to rest, not after every collection. */
JS_EXTERN void JS_ReleaseSpareMemory(JSRuntime *rt);
/* What a WeakRef was made for or asked for stays alive until the job ends. By default that is where the outermost call returns to the host. A host whose jobs are
   longer, several calls and then the microtasks, sets `host_ends`: then only JS_EndJob ends a job. Such a host has to call it again and again, or every target
   that was ever asked for stays: memory without a bound. JS_EndJob may be called with JS code on the stack, for a checkpoint that a function called by JS makes:
   what that code holds itself stays alive. When `host_ends` is taken back, the job ends with the next outermost call. */
JS_EXTERN void JS_SetHostEndsJobs(JSRuntime *rt, bool host_ends);
JS_EXTERN void JS_EndJob(JSRuntime *rt);

/* ---- Buffers --------------------------------------------------------------- */

typedef struct QJSStore QJSStore;  /* counted, safe on any thread */
/* free_func gets data when the last count is gone, on any thread; may be NULL.
   max_len == 0: fixed length. */
JS_EXTERN QJSStore *JS_NewStore(void *data, size_t len, size_t max_len,
                                bool shared,
                                void (*free_func)(void *data, size_t len,
                                                  void *opaque),
                                void *opaque);
JS_EXTERN void JS_StoreUnref(QJSStore *s);
JS_EXTERN void *JS_StoreData(const QJSStore *s);
JS_EXTERN size_t JS_StoreLength(const QJSStore *s);
JS_EXTERN size_t JS_StoreMaxLength(const QJSStore *s);
JS_EXTERN bool JS_StoreIsShared(const QJSStore *s);
JS_EXTERN bool JS_StoreIsResizable(const QJSStore *s);
/* The buffer takes a count of its own. */
JS_EXTERN JSValue JS_NewArrayBufferFromStore(JSContext *ctx, QJSStore *s);
/* A new count. NULL if the buffer is detached. Works for every buffer. The
   store of a buffer whose memory the program gave with a realloc function
   (JS_NewArrayBuffer) calls that function: let go of it on the runtime's thread
   and before the runtime is freed. So is the store of any buffer of a runtime
   with an allocator of its own (JS_NewRuntime2). The other stores may outlive it. */
JS_EXTERN QJSStore *JS_GetArrayBufferStore(JSContext *ctx, JSValueConst buffer);

typedef struct QJSBufferInfo {
    uint8_t *data;
    size_t length;
    bool detached, detachable, shared;
} QJSBufferInfo;
/* For an ArrayBuffer or SharedArrayBuffer. Not a safepoint. */
JS_EXTERN void JS_GetBufferInfo(JSValueConst buffer, QJSBufferInfo *out);
/* For a typed array or DataView. `buffer` is borrowed. Not a safepoint. */
typedef struct QJSViewInfo {
    JSValueConst buffer;
    uint8_t *data;             /* with the offset; NULL if out of bounds */
    size_t offset, byte_length;
    int type;                  /* JSTypedArrayEnum, -1: DataView */
} QJSViewInfo;
JS_EXTERN void JS_GetViewInfo(JSValueConst view, QJSViewInfo *out);
/* `length`: in elements, for a DataView in bytes. */
JS_EXTERN JSValue JS_NewTypedArrayView(JSContext *ctx, JSValueConst buffer,
                                       size_t offset, size_t length, int type);
JS_EXTERN void JS_SetDetachKey(JSContext *ctx, JSValueConst buffer,
                               JSValueConst key);
/* TypeError if the key is another one. */
JS_EXTERN int JS_DetachWithKey(JSContext *ctx, JSValueConst buffer,
                               JSValueConst key);

/* ---- The process --------------------------------------------------------- */

/* Before the first runtime: the engine installs no handler for SIGSEGV and
   SIGBUS, and the host calls JS_HandleWasmSignal in its own. */
JS_EXTERN void JS_KeepSignalHandlers(void);
/* Whether the JIT runs, and if not, a text that says why (`reason` may be
   NULL). JS_SetRandomSource is in quickjs.h. */
JS_EXTERN bool JS_JITIsRunning(JSRuntime *rt, const char **reason);

/* ---- WebAssembly -------------------------------------------------------- */

typedef struct QJSWasmModule QJSWasmModule;   /* counted, any thread */
/* Borrowed from `obj`. NULL if it is no WebAssembly.Module. */
JS_EXTERN QJSWasmModule *JS_GetWasmModule(JSContext *ctx, JSValueConst obj);
/* The object takes a count of its own. */
JS_EXTERN JSValue JS_NewWasmModuleObject(JSContext *ctx, QJSWasmModule *m);
JS_EXTERN QJSWasmModule *JS_WasmModuleRef(QJSWasmModule *m);
JS_EXTERN void JS_WasmModuleUnref(QJSWasmModule *m);
JS_EXTERN const uint8_t *JS_WasmModuleBytes(QJSWasmModule *m, size_t *len);
/* 1 allowed, 0 refused with the engine's own error, -1 exception pending */
JS_EXTERN void JS_SetWasmCodegenHook(JSRuntime *rt,
                                     int (*hook)(JSContext *ctx, void *opaque),
                                     void *opaque);

/* ---- Small questions ------------------------------------------------------- */

/* Afterwards a change of the prototype fails as for an immutable prototype
   exotic object. TypeError for an error object or a proxy. */
JS_EXTERN int JS_SetImmutablePrototype(JSContext *ctx, JSValueConst obj);
/* As the revoke function of Proxy.revocable. TypeError if it is no proxy. */
JS_EXTERN int JS_RevokeProxy(JSContext *ctx, JSValueConst proxy);
/* The target of a bound function, JS_UNDEFINED for any other value. */
JS_EXTERN JSValue JS_GetBoundTarget(JSContext *ctx, JSValueConst func);
/* Where a function starts in its script: 0-based, with the line and column
   offsets of the script added; position in UTF-16 units of the source. False if
   it has no source. Not a safepoint. */
JS_EXTERN bool JS_GetFunctionPlace(JSContext *ctx, JSValueConst func, int *line,
                                   int *column, int *position);
/* False if no script of the runtime that is still alive has this id. The first
   is not a safepoint. The second gives a string, or JS_UNDEFINED. */
JS_EXTERN bool JS_GetScriptInfoById(JSContext *ctx, int script_id,
                                    QJSScriptInfo *out);
JS_EXTERN JSValue JS_GetScriptSource(JSContext *ctx, int script_id);
/* The number of the first script after `script_id`; 0: there is none. */
JS_EXTERN int JS_GetNextScriptId(JSRuntime *rt, int script_id);
/* 0-based, for an offset in the module's source. Not a safepoint. */
JS_EXTERN bool JS_ModuleOffsetToPlace(JSModuleDef *m, int offset, int *line,
                                      int *column);
/* Not safepoints. */
JS_EXTERN bool JS_PromiseHasHandler(JSValueConst promise);
JS_EXTERN bool JS_IsViewLengthTracking(JSValueConst view);
/* A view whose length follows its resizable buffer. type: JSTypedArrayEnum, -1:
   DataView. Uses the intrinsic constructor. */
JS_EXTERN JSValue JS_NewTrackingView(JSContext *ctx, JSValueConst buffer,
                                     size_t offset, int type);
/* As JS_NewContextWithGlobal, but `global` becomes the global object again. It
   must come from JS_DetachGlobalObject and from the same template. It loses all
   properties it had, also those that cannot be deleted, and gets the built-in
   ones of the new context. */
JS_EXTERN JSContext *JS_NewContextReusingGlobal(JSRuntime *rt,
                                                const QJSHostTemplate *t,
                                                JSValueConst global);
/* The context gets an empty global object; the old one, which the caller may
   hold, belongs to no context until it is used again. */
JS_EXTERN int JS_DetachGlobalObject(JSContext *ctx);
/* A WebAssembly.Memory over a shared store. maximum_pages -1: none. The arguments
   may come from hostile serialized data, and compiled code may rely on guard
   pages. So this throws a TypeError unless a shared WebAssembly.Memory made the
   store, and the maximum and memory64 are the ones it was made with. The size is
   that of the memory now, also when the store is of an earlier, smaller one. */
JS_EXTERN JSValue JS_NewWasmMemoryObject(JSContext *ctx, QJSStore *s,
                                         int64_t maximum_pages, bool memory64);
/* What WebAssembly.compileStreaming and .instantiateStreaming do once they have
   all bytes: a promise. */
JS_EXTERN JSValue JS_WasmFromStream(JSContext *ctx, bool instantiate,
                                    JSValueConst bytes, JSValueConst imports,
                                    JSValueConst options);
/* For a WebAssembly.Memory; false for anything else. Not a safepoint. */
JS_EXTERN bool JS_GetWasmMemoryInfo(JSValueConst memory, int64_t *maximum_pages,
                                    bool *memory64);

#ifdef __cplusplus
}
#endif

#endif /* QUICKJS_EMBED_H */
