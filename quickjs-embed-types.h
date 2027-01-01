/*
 * What the engine keeps for the embedding interface (quickjs-embed.h). Included by quickjs.c only, in builds with QJS_EMBED.
 */
#include "quickjs-embed.h"

#if !QJS_REGVM || !QJS_NAN_BOXING64
#error QJS_EMBED needs the register VM and NaN boxed values
#endif

/* Where something is in the code. The line and column are looked up in `bc` when they are needed, or are here. */
typedef struct JSThrowPlace {
    struct JSFunctionBytecode *bc; /* counted, or NULL */
    uint32_t key;
    struct JSObject *script; /* counted; not needed with `bc` */
    int line, col;           /* from 1; 0: there is no place, unless there is `bc` */
    bool in_source;          /* of a mistake in the source, not of a throw */
    int len;                 /* then: the bytes that are marked, on that line; -1: a word, if there is one */
} JSThrowPlace;

/* A script or module that was compiled for the host. It belongs to an object of the class JS_CLASS_SCRIPT, which each of its functions holds a
   count of, so that the collector sees what the host's data refers to. */
typedef struct JSScript {
    struct list_head link; /* JSEmbedRT.scripts */
    struct JSObject *obj;
    int id;
    JSValue name, source_url, source_map_url, host_data;
    int line_offset, column_offset;
    uint32_t host_hash;
    bool is_module, is_eval;
    bool ascii;           /* the text has no other characters */
    JSValue eval_name;    /* of an `eval`: the function that called it, a string or null, and where */
    JSThrowPlace eval_place;
    JSValue import_name;  /* and the name of the script around all of them, from where it imports */
    JSAtom filename; /* the name as the functions have it */
    struct JSSourceText *text; /* counted. NULL: not known, as for the code of an `eval` */
    int skip, skip_end; /* what was put before and after the host's text */
    struct JSModuleDef *module; /* not counted; NULL once it is gone */
    uint8_t *code; /* saved, from which other contexts than the one it was compiled in get functions of their own */
    size_t code_len;
    struct JSInferredName *names; /* js_infer_script: sorted by place */
    int name_count;
    bool names_known;
} JSScript;

typedef struct JSInterruptRequest {
    struct JSInterruptRequest *next;
    void (*fn)(JSContext *ctx, void *opaque);
    void *opaque;
} JSInterruptRequest;

/* A queue of jobs that a context has instead of the runtime's. */
struct QJSJobQueue {
    struct list_head link;
    struct JSJobEntry *first, *last;
    int users; /* the contexts that have it */
    bool running, freed;
};

/* JSEmbedRT.attention */
#define JS_ATT_REQUESTS    1 /* functions wait to be called */
#define JS_ATT_TERMINATE   2 /* a termination was asked for */
#define JS_ATT_TERMINATING 4 /* it was raised, and has not ended */
#define JS_ATT_COLLECTED   8 /* the host hears of a collection in pieces */

#define JS_STORE_KEPT_SIZES 16

typedef struct JSEmbedRT {
    JSScript *magic; /* the lexer looks for such comments of it */
    int mistake_len;        /* JSThrowPlace.len of what the parser reported last */
    QJSHostState *hs; /* never NULL: `own` when the host has given none */
    QJSHostState own;
    const QJSHostHooks *hooks;
    struct JSObject *real;  /* the next operation on it does not ask its hooks */
    struct JSObject *setup; /* no operation on it does: the global object of a context that is being made */
    const struct JSNewGlobal *new_global; /* what the context that is being made gets as its global object */
    QJSDeathHook *death;

    struct list_head scripts;
    int last_script_id;
    struct JSObject *cur_script;  /* what functions that are made now belong to */
    struct JSObject *next_script; /* what those of the next evaluation belong to */
    int column;                   /* before the first character of that */
    JSAtom kept_sites;            /* private: what Error.captureStackTrace saw, of an object that is no error */
    QJSJobQueue *finalizers;      /* the host's queue for the callbacks of FinalizationRegistry, or NULL */
    void (*wake_finalizers)(JSRuntime *rt, void *opaque);
    void *wake_finalizers_opaque;
    struct JSJobEntry *reaction;  /* the reaction of a promise that runs */
    bool keep_frames;             /* also the frames of a throw of a value that is no error */
    struct JSErrorStackData *thrown_sites; /* of `thrown`, with keep_frames */
    JSAtom kept_name;             /* private: js_keep_constructor_name */
    JSAtom maker_name;            /* private: js_note_maker */
    int wrapped_start, wrapped_end; /* the text of the host in that of a wrapped function which is compiled; both 0: it is none */
    int hashbang;                 /* where in the text that is compiled a #! line may be besides its start; 0: nowhere */
    struct JSSourceText *text;    /* what is compiled or read, when a script has it */
    bool writes_code, reads_code; /* functions have their place in the script instead of a text */
    struct JSModuleDef *module_starts; /* its body is called next */
    QJSImportHook *import_hook;
    QJSImportMetaHook *meta_hook;
    void *import_opaque;
    QJSCodegenHook *codegen_hook;
    void *codegen_opaque;
    int (*wasm_codegen_hook)(JSContext *ctx, void *opaque);
    void *wasm_codegen_opaque;

    struct list_head queues;
    JSValue continuation;
    struct JSStackFrame *jobs_frame; /* the frame in which the jobs were started that run now */
    QJSJobErrorHook *promise_hook_error;
    void *promise_hook_error_opaque;
    QJSRejectHook *reject_hook;
    void *reject_opaque;
    uint32_t context_hooks; /* contexts that have promise hooks */

    QJSPrepareStackHook *prepare_hook;
    void *prepare_opaque;
    /* the last value thrown that is no error object, and where that was */
    JSValue thrown;
    JSThrowPlace thrown_place;
    bool place_waits;         /* something was thrown, and no frame was left since */
    int unnamed_kind;         /* js_unnamed_kind */
    struct JSObject *unnamed; /* the error whose message still needs a name, not counted */

    uint32_t attention; /* JS_ATT_x; any thread writes it */
    QJSBeforeHostCall *before_call; /* NULL while the host has nothing to do before a call */
    JSInterruptRequest *requests, **requests_end; /* under js_embed_mutex */
    struct JSAtomicsWaiter *waiter; /* the runtime sleeps in Atomics.wait; under js_atomics_mutex */

    QJSGCHooks gc;
    QJSCollected collected;      /* the host has not heard of it yet: count is not 0 */
    bool has_gc_hooks, in_gc_hook, in_limit_hook, in_collected_hook, has_cells;
    QJSZoneNameHook *zone_name;
    int64_t external;
    size_t external_taken; /* by how much external memory has brought the next collection forward */
    int64_t external_then; /* `external` at the last collection, or the least since */
    int64_t buffer_bytes; /* in the stores that the engine made; malloc_size has them too */
    uint32_t hash_seed;
    /* blocks of small stores that wait for the next buffer, by size: js_store_drop */
    struct QJSStore *stores[JS_STORE_KEPT_SIZES];
    uint16_t nstores[JS_STORE_KEPT_SIZES];
    const void *owner; /* the thread that may use the runtime: the address of its js_thread_mark */
} JSEmbedRT;
