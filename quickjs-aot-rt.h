/* AOT runtime ABI: the whole contract between the generated unit (aot_unit.c)
   and the engine. Self-contained: only quickjs.h, with JSRegRun opaque. An ABI
   change bumps QJS_AOT_ABI; the engine refuses a unit whose qjs_aot_abi does
   not match. */
#ifndef QUICKJS_AOT_RT_H
#define QUICKJS_AOT_RT_H

#include "quickjs.h"

/* The register-frame handle. Opaque here; defined in quickjs.c. */
typedef struct JSRegRun JSRegRun;

/* The calling convention for the shared runtime stubs the generated code calls
   on a slow path, an IC miss or a generic operation. Clang's `preserve_most`
   says the stub clobbers almost no caller-saved registers, so generated code
   keeps its live values in registers across the call instead of spilling them.
   Declarations and definitions both use it, so the compiler checks that they
   agree; without the attribute the two sides still link and run. */
#if defined(__has_attribute) && __has_attribute(preserve_most)
#define QJS_AOT_STUB __attribute__((preserve_most))
#else
#define QJS_AOT_STUB
#endif

/* A value a hot stub returns in one vector register. Returned as a struct, a JSValue
   comes back in two general registers, and a caller that spills it stores two 8-byte
   halves, which a later 16-byte load of the slot cannot forward from (a stall of a dozen
   cycles); a vector is stored whole. */
#if defined(__x86_64__) && !QJS_NAN_BOXING64 && !(defined(JS_NAN_BOXING) && JS_NAN_BOXING)
typedef long long JSValueV __attribute__((vector_size(16)));
#define QJS_AOT_VEC_JSVALUE 1
static inline JSValue js_from_v(JSValueV x) { JSValue v; __builtin_memcpy(&v, &x, sizeof v); return v; }
static inline JSValueV js_to_v(JSValue v) { JSValueV x; __builtin_memcpy(&x, &v, sizeof x); return x; }
#else
typedef JSValue JSValueV;
static inline JSValue js_from_v(JSValueV x) { return x; }
static inline JSValueV js_to_v(JSValue v) { return v; }
#endif

/* QJS_DRC changes the ownership rule for a register store, and the NaN-boxing
   choice changes the width and encoding of a JSValue, so both are part of the
   ABI: a unit built with a different one is refused at bind. */
#ifndef QJS_DRC
#define QJS_DRC 1
#endif
#ifndef QJS_NAN_BOXING64
#define QJS_NAN_BOXING64 0
#endif

#ifndef QJS_AOT_ABI
#define QJS_AOT_ABI (7u | ((uint32_t)QJS_DRC << 8) | ((uint32_t)QJS_NAN_BOXING64 << 9))
#endif

/* The engine's object layouts the generated code reads at constant offsets.
   `js_aot_gen_layout` (engine) fills this from the engine's own structs and
   sets `hash`; the generator writes it into quickjs-aot-layout.h and the
   runtime re-derives the hash at bind. A layout change therefore invalidates an
   old unit instead of corrupting it. All fields are uint32 so the hash is a
   well-defined word fold, and it covers every field after `hash` itself. */
/* The activation record a frameless function that makes calls leaves on `rt->aot_fl_top`
   while it runs. Such a function has no JSRegRun, so without this its frame would be
   missing from the backtrace of an error a callee creates. `pc` is the bytecode offset
   of the call in progress. `roots` and `nroots` publish the argument window of the call in
   progress as a root range, because the function has no register file the collector
   scans. Records live on the C stack and are linked innermost-first.

   Bodies inlined into such a function share its record. One of them at a time is in the middle
   of a call to a compiled function that has its own record: `ifunc`, when set, is that body's
   function (borrowed: the caller's window keeps it alive for the call) and `ipc` the bytecode
   offset of the call. It is reported as a frame between the callee's and the record's own. */
typedef struct JSAotFlRec {
    struct JSAotFlRec *prev;
    JSObject *func;
    uint32_t pc;
    uint32_t nroots;
    JSValue *roots;
    JSObject *ifunc;
    uint32_t ipc;
    /* 1 once the record is on rt->aot_fl_top: a body links it only around a safepoint (a call, a collection, a poll), so a call that
       returns without one pays nothing for it. */
    uint32_t linked;
    /* The innermost activation with a frame outside this function, or NULL when it is not known (a call through a native
       function): a backtrace puts the record inside it. Two functions the C compiler put into one C function have their frame
       and their record at addresses that say nothing about their order. */
    struct JSRegRun *outer;
} JSAotFlRec;

typedef struct JSAotGenLayout {
    uint32_t hash;
    uint32_t sizeof_JSObject, sizeof_JSShape, sizeof_JSProperty, sizeof_JSString;
    uint32_t sizeof_JSValue;
    uint32_t off_object_class_id, off_object_shape, off_object_prop;
    uint32_t off_object_prop_inline_cap_byte;
    uint32_t off_shape_prop_size, off_shape_prop_count, off_shape_proto,
             off_shape_hash_table;
    uint32_t off_property_u_value;
    uint32_t off_shape_property_flags_atom;
    /* The contracted layouts: the id in a JSShape, the runtime's shape array and
       count, and the bit word that records a broken contract. */
    uint32_t off_shape_layout_id;
    uint32_t off_shape_ysite;
    uint32_t class_proxy;
    uint32_t off_rt_layout_broken, off_rt_layout_shape, off_rt_layout_count;
    uint32_t off_rt_htmldda;
    uint32_t off_string_len_bits, off_string_strv;
    uint32_t off_jsvalue_tag, off_jsvalue_u;
    /* The register-PIC entry the compiled named read tests inline, and the
       ABI constants it compares against (the entry kind, the no-site marker and
       the lazy-JSON tag). */
    uint32_t sizeof_JSRegPIC;
    /* The number of caching ways a site owns. A polymorphic site installs its
       later shapes in way 1 and up, so a reader that looks only at way 0 misses
       them; the inline read probes every way, as the interpreter does. */
    uint32_t reg_pic_ways;
    /* Where JSFunctionBytecode holds the number of PIC sites: the stride
       between a site's ways, read from the running function rather than
       baked in, so a unit cannot disagree with its bytecode. */
    uint32_t off_fnbc_pic_count;
    uint32_t off_regpic_shape, off_regpic_slot_off, off_regpic_kind;
    uint32_t reg_pic_own, reg_pic_proto, reg_ic_none;
    /* The binary sub-operations the inline arithmetic path names, from
       JSRegBinaryOp. */
    uint32_t reg_bin_add, reg_bin_sub, reg_bin_mul, reg_bin_div, reg_bin_mod;
    uint32_t reg_bin_lt, reg_bin_lte, reg_bin_gt, reg_bin_gte;
    uint32_t reg_bin_strict_eq, reg_bin_strict_neq;
    uint32_t reg_bin_eq, reg_bin_neq;
    uint32_t reg_cmp_invert, reg_bin_is_undef, reg_bin_is_not_undef;
    /* The compiled named store's inline hit: the own-writable entry kind, and
       the byte and mask of JSObject.is_prototype (a store to a prototype goes
       to the engine, which invalidates the prototype epoch). */
    uint32_t reg_pic_own_w;
    uint32_t off_object_flags_byte, object_is_prototype_mask;
    /* The unary sub-operations the inline unary path names, from
       JSRegUnaryOp. */
    uint32_t reg_un_neg, reg_un_inc;
    /* The frame and bytecode fields the prologue reads: a compiled entry
       otherwise pays five cross-unit accessor calls. Only offsets are shared:
       JSRegRun's size differs between the QJS_AOT and QJS_AOT_GEN builds (the
       deopt pc is AOT-only), and the engine owns every allocation. */
    uint32_t off_regrun_b, off_regrun_pic, off_regrun_var_buf;
    uint32_t off_regrun_arg_buf, off_regrun_func, off_regrun_this_obj;
    /* The call's argument count (a uint16_t) and the argument vector the activation was called with (record frames only). */
    uint32_t off_regrun_argc, off_regrun_argv;
    uint32_t off_regrun_flags, off_regrun_sf, off_regrun_caller;
    uint32_t off_fnbc_regvm_code, off_fnbc_regvm_pic_holder;
    uint32_t off_fnbc_var_count, off_fnbc_arg_count;
    uint32_t off_fnbc_regvm_reg_count, off_fnbc_var_ref_count;
    /* The runtime fields an inline global-read hit tests. */
    uint32_t off_rt_gv_cell_gen;
    /* The context's back-edge counter, decremented inline by a compiled loop. */
    uint32_t off_ctx_interrupt_counter;
    /* The context's runtime, for the inline global-read hit's generation. */
    uint32_t off_ctx_rt;
    /* What a direct call to a compiled leaf checks on its callee: the function
       object's bytecode, that bytecode's compiled entry, and its caches. */
    uint32_t off_object_func_bytecode, class_bytecode_function;
    uint32_t off_fnbc_aot_fn, off_fnbc_regvm_pic, off_fnbc_aot_ident;
    /* The array element read: a fast array's length and element vector, and
       the class id of an ordinary array. Read inline so a compiled `a[i]` is
       a class check, a bounds check and a load. */
    uint32_t off_object_array_count, off_object_array_values, class_array;
    /* The classes of the typed arrays whose elements a body reads and writes in place. */
    uint32_t class_uint8c_array, class_int8_array, class_uint8_array, class_int16_array;
    uint32_t class_uint16_array, class_int32_array, class_uint32_array;
    uint32_t class_float32_array, class_float64_array;
    /* A string value's length word, the context's per-class prototype table and the class
       of String.prototype's holder. */
    uint32_t string_len_mask, off_ctx_class_proto, class_string;
    /* In a flat string's header: the wide-character bit (first word) and the kind bits
       (second word). */
    uint32_t string_wide_mask, string_kind_mask;
    /* The flag bits of a shape property entry (first word; the atom is the second). */
    uint32_t shape_prop_tmask;
    /* The runtime's table of one-character strings (code units below 256). */
    uint32_t off_rt_onechar;
    /* The per-site polymorphic property cache: where the bytecode's allocation
       is, the stride between sites, and the ways per site. */
    uint32_t off_fnbc_aot_poly, off_fnbc_aot_poly_sites, aot_poly_ways;
    /* The byte and mask of `holey`: an inline array access refuses a holey
       array, as the engine's own fast store does, since filling a hole has
       bookkeeping the inline path does not do. */
    uint32_t off_object_holey_byte, object_holey_mask;
    /* The cache entry kind of a holder two prototypes up, and the byte and mask of
       `is_HTMLDDA`: an inline null test of an object has to ask it. */
    uint32_t reg_pic_proto2, off_object_htmldda_byte, object_htmldda_mask;
    /* What an inline append to a dense array tests: the object's `extensible` and `fast_array`
       bits, the capacity of its element storage, and in the context the initial array shape
       (an array of that shape has Array.prototype and `length` as its first property) and the
       "standard array prototype" bit (no indexed accessor on the prototype chain). */
    uint32_t off_object_ext_byte, object_ext_mask, off_object_fast_array_byte, object_fast_array_mask;
    uint32_t off_array_size, off_ctx_array_shape, off_ctx_std_array_proto_byte, ctx_std_array_proto_mask;
    /* The global variable cell sets: a store to a global the read cache holds is a lookup of
       the atom's set, a generation test and a store into the slot when the cell says the
       property is plainly writable. */
    uint32_t off_ctx_gv_cells, sizeof_gv_cell, gv_cell_sets, gv_cell_ways;
    uint32_t off_gvc_atom, off_gvc_gen, off_gvc_slot, off_gvc_wr;
    /* Where the runtime counts changes of its property cache entries. */
    uint32_t off_rt_pic_epoch;
    /* The rest of the light-frame header a generated native entry writes, so
       it can build the frame the engine's own light call builds. The header is
       the frame's first `light_prefix_slots` words; `off_regrun_fr` is where
       the register file starts, and `off_regrun_hdr_pack` is the one 64-bit
       store that sets the destination, the argument count and the flag word
       together. */
    uint32_t off_regrun_ret_ip, off_regrun_fr, off_regrun_var_refs;
    uint32_t off_regrun_hdr_pack, off_regrun_cap_ip;
    uint32_t off_fnbc_realm;
    /* Parking a coroutine at a yield, and taking the resume value, in compiled code: the control depth and the resume marker of the
       activation, and the resting state of its JSStackFrame. */
    uint32_t off_regrun_nctl, off_regrun_resume_marker;
    /* A for-of over an array, stepped in compiled code: the activation's control records and the kind of a loop's (JSRegCtl, whose first
       member is the next index). */
    uint32_t off_regrun_ctl, sizeof_regctl, off_regctl_kind, regctl_iter;
    uint32_t off_sf_cur_pc, off_sf_cur_sp, off_sf_rv_owns_regs;
    uint32_t off_rt_regvm_cur, off_rt_stack_limit, off_rt_fl_top;
    /* Parking a plain object inline (the side array of parked objects, see JSRuntime.zpark), the state it reads and the
       parked bit of the allocator header (a byte `off_zct_back` before the object, bit mask `zct_mask`). */
    uint32_t off_rt_zpark, off_rt_zpark_len, off_rt_zpark_cap, off_rt_zct_nobj, off_rt_drc_in_reconcile, off_rt_gc_phase;
    uint32_t off_zct_back, zct_mask, class_object;
    uint32_t off_rt_drc_pend, off_rt_drc_pend_i;
    /* Allocating a plain object of an inline-capacity shape in compiled code (js_new_plain_object's cached-block path): the runtime's
       block cache, its accounting words and GC list head, the object literal template, and per inline capacity 0..4 the arena class,
       the accounting delta of a block, and the first 8 bytes of the object body from the flags (what js_new_plain_object stores). */
    uint32_t off_rt_blkcache, off_rt_blkcache_n, off_rt_malloc_count, off_rt_malloc_size, off_rt_malloc_limit, off_rt_gc_obj_list;
    uint32_t off_fnbc_objlit_tab, sizeof_objlit_tpl, off_tpl_shape, off_tpl_prop_count, off_object_u, plain_gcbyte, js_obj_inline_props;
    uint32_t plain_bsi[32], plain_acct[32], plain_hdr_lo[32], plain_hdr_hi[32];   /* inline capacities 0..31 (prop_inline_cap is 5 bits): the block cache or the nursery */
    uint32_t off_fnbc_ctor_final_shape, off_fnbc_ctor_fn_shape, off_fnbc_ctor_proto_slot, off_fnbc_ctor_fused_ok, off_fnbc_inst_inline_cap, object_ctor_mask;
    uint32_t off_object_func_var_refs;
    uint32_t light_prefix_slots;
    /* The frame flags a generated native entry composes, from REGVM_FLAG_*. */
    uint32_t regvm_flag_light, regvm_flag_c_entry, regvm_flag_stack;
    uint32_t regvm_flag_trivial_ret, regvm_flag_same_realm;
    /* How far before an object pointer its reference count lives (an int in
       the allocator's block header, js_rc()), so a unit counts a reference
       inline instead of calling JS_DupValue. */
    uint32_t off_rc_back;
    /* Where a closure cell keeps the pointer to its value, so a unit reads a
       captured variable through the function object's cell vector inline. */
    uint32_t off_varref_pvalue;
    /* A C function object: its class id and where it keeps the function pointer
       and the magic number, so a unit can tell a builtin from any other callee. */
    uint32_t class_c_function, off_cfunc_c_function, off_cfunc_magic;
    /* The inline replay of a cached add-transition store: the cell's epoch stamp and
       kind, the runtime's epoch, and the object's flag word (where it is, the
       extensible bit, the bits that forbid the replay, and the inline slot
       capacity's mask and shift). */
    uint32_t off_regpic_misses, reg_pic_add_w, off_rt_ic_epoch, off_rt_put_epoch, off_rt_shape_free_epoch, off_fnbc_regvm_len;
    uint32_t off_object_flags16, object_extensible_mask, object_noadd_mask;
    uint32_t object_inline_cap_mask, object_inline_cap_shift;
    /* A rope whose linearised form is memoised holds the flat string on the left and the
       empty string on the right: where those two values sit. */
    uint32_t off_rope_left, off_rope_right;
    /* The epoch at which the typed-array `length` accessor was last validated. */
    uint32_t off_ctx_ta_len_epoch;
    /* An array iterator's step, read inline: the iterator's class, where it keeps its array,
       kind and index, the kind of a values iterator, and where a builtin C function keeps its
       prototype tag and the tag of an iterator `next`. */
    uint32_t class_array_iterator, off_array_iter_obj, off_array_iter_kind, off_array_iter_idx;
    uint32_t array_iter_kind_value, off_cfunc_cproto, cfunc_cproto_iterator_next;
    /* The prototype tag of a builtin that takes a magic number (Array's push and pop are such). */
    uint32_t cfunc_cproto_generic_magic;
    /* Whether arrays may hold int32 or double elements (QJS_PACKED_ARRAYS), and the byte holding
       the array's storage kind: any non-zero kind means the elements are not JSValues. */
    uint32_t packed_arrays, off_object_arr_kind;
    /* The for-in read memo: the shape, the key string (NULL unless a data property) and the
       slot index of the name the last for-in step yielded. */
    uint32_t off_rt_forin_shape, off_rt_forin_key, off_rt_forin_idx;
    /* A for-in step read inline: the iterator's class, where its object keeps the JSForInIterator,
       and where that keeps the enumerated object, the index and the pinned shape; a shape's
       hash mask; a shape property's size, where its atom sits, and in its first word the
       enumerable bit; the runtime's memo atom and its atom table. */
    uint32_t class_for_in_iterator, off_jsobject_forin, off_fii_obj, off_fii_idx, off_fii_pin;
    uint32_t off_shape_hash_mask, sizeof_shape_prop, off_shape_prop_atom, shape_prop_enum_mask;
    uint32_t off_rt_forin_atom, off_rt_atom_array;
    /* A builtin called straight from a site: where a C function object keeps its realm, and the
       runtime's byte that holds collections off for the length of the call. */
    uint32_t off_cfunc_realm, off_rt_gc_hold;
    /* The receivers and arguments such a call is admitted for: the Map and Set classes, and the
       byte and mask of an object's exotic-handlers bit. */
    uint32_t class_map, class_set, off_object_exotic_byte, object_exotic_mask;
    /* A string constant read inline from the atom table: in a string's second header word, the
       atom-type bits and their value for a string atom. */
    uint32_t string_atom_type_mask, string_atom_type_str;
    /* The runtime's count of atoms freed, which a cached absent-name verdict keyed by a key string's address validates against. */
    uint32_t off_rt_atom_free_epoch;
    /* The context's shape of `{}` (no property, Object.prototype), which an inline `{}` takes. */
    uint32_t off_ctx_object_shape;
    uint32_t off_fnbc_cpool;
    /* Whether a typed array's elements may be stored to: from the array to its JSTypedArray, from there to the buffer object, its
       JSArrayBuffer, and the byte that says the buffer is immutable, which is fixed when the buffer is made. */
    uint32_t off_object_typed_array, off_typed_array_buffer, off_object_array_buffer, off_array_buffer_immutable;
} JSAotGenLayout;

QJS_AOT_STUB JSValue qjs_aot_new_from_shape(JSContext *ctx, void *shape);
QJS_AOT_STUB JSValue qjs_aot_new_from_shape_cap(JSContext *ctx, void *shape, uint32_t cap);
/* The digest of a bytecode function (the unit's binding key), whether or not it has been called: 1 with 16 bytes, or 0. */
QJS_AOT_STUB int qjs_aot_function_digest(JSValue fnv, uint8_t out[16]);

/* Fold every field after `hash` (the hash field itself is excluded). Shared by
   the generator and the runtime. */
static inline uint32_t qjs_aot_layout_hash(const JSAotGenLayout *l)
{
    const uint32_t *p = (const uint32_t *)l;
    uint32_t h = 2166136261u;
    size_t i;

    for (i = 1; i < sizeof(*l) / sizeof(uint32_t); i++)
        h = (h ^ p[i]) * 16777619u;
    return h;
}

/* The unit's layout hash; defined by a generated unit, checked at bind. */
extern const uint32_t qjs_aot_layout;

/* Sentinels returned by qjs_aot_step; they mirror REGVM_COLD_RET and
   REGVM_STEP_SUSPEND in quickjs.c. */
#define QJS_AOT_COLD_RET ((uint8_t *)1)
#define QJS_AOT_SUSPEND  ((uint8_t *)2)

/* `JSRegRun.deopt_pc` holds this when the activation is not deopting. */
#define QJS_AOT_NO_DEOPT 0xffffffffu

/* A deopt with no guard site: an entry that is not pc 0, a control transfer
   the compiled graph does not model, or an unwind that resumes in the
   interpreter. It is not counted against any guard, so nothing gets disabled
   for leaving compiled code on a path it never compiled. */
#define QJS_AOT_NO_SITE 0xffffffffu

/* One generated function: digest, entry, reserved flags. The table is sorted
   by `digest`. */
typedef JSValue (*JSAotFn)(JSContext *ctx, JSRegRun *f, JSValue *fr,
                           uint32_t entry_pc);
typedef JSValue (*JSAotNFn)(JSContext *ctx, JSRegRun *caller_f, JSObject *co,
                            JSValue this_obj, JSValue *argv, int argc);
typedef struct JSAotEntry {
    uint8_t digest[16];
    JSAotFn fn;
    JSAotNFn nfn;        /* the native entry, or NULL: a caller enters here without a frame */
    uint32_t flags;
    uint32_t code_crc;   /* IRVERIFY: hash of the register program */
    /* The register file the unit compiled this body for: at least the program's
       `regvm_reg_count`, and WIDER when the generator allocated registers above
       the program's own (a virtual object's argument window, a hoisted global
       read). Those registers hold counted values too, so a collector scanning
       only `regvm_reg_count` would miss them. The count is published here rather
       than by raising `regvm_reg_count`, because that field also POSITIONS
       `var_refs` and the handshake slots in the interpreter's flat frame layout.
       0 for a function emitted before this field existed: the engine then falls
       back to the program's own count. */
    uint32_t reg_count;
} JSAotEntry;

/* The unit's table and size, referenced weakly by the engine; qjs_aot_count
   is 0 without a unit. `qjs_aot_cell_count` and `qjs_aot_site_count` are the
   number of assumption cells and deopt sites the unit declares; the runtime
   allocates its own arrays of those sizes at first use.
   `qjs_aot_deopt_site_func` maps a deopt site to the index of its function in
   `qjs_aot_table`, or UINT32_MAX when that function was not emitted, so the
   engine can disable a function whose guards keep failing. */
extern const JSAotEntry qjs_aot_table[];
extern const uint32_t qjs_aot_count;
extern const uint32_t qjs_aot_abi;
extern const uint32_t qjs_aot_cell_count;
extern const uint32_t qjs_aot_site_count;

/* The unit's teardown, called once at the start of JS_FreeRuntime: it drops the
   counted references its site and layout caches hold and forgets the runtime that
   owned them. A build with no unit defines nothing here; the engine's reference
   is weak. */
void qjs_aot_release(JSRuntime *rt);

#ifndef QJS_AOT_CLAIM_NOREF
/* One byte per (layout, slot) in JSRuntime.aot_slot_claim. A layout id has 6 bits (at most 63
   layouts), so an object claim is the id itself (the object's shape ends that layout, or the
   value is null/undefined) and CLAIM_OBJ_NN adds 0x40 (never null/undefined). */
#define QJS_AOT_CLAIM_NOREF 0x80
#define QJS_AOT_CLAIM_INT 0x81
#define QJS_AOT_CLAIM_OBJ(l) ((l))
#define QJS_AOT_CLAIM_OBJ_NN(l) (0x40 | (l))
#define QJS_AOT_CLAIM_MAX_LAYOUTS 63
_Static_assert(QJS_AOT_CLAIM_MAX_LAYOUTS == (QJS_AOT_CLAIM_OBJ_NN(63) & 0x3f), "a layout id fits in 6 bits");
#endif
extern const uint32_t qjs_aot_deopt_site_func[];

/* ABI entry points implemented by the engine. */
QJS_AOT_STUB uint8_t *qjs_aot_step(uint8_t *ip, JSValue *fr, JSRegRun *f, JSContext *ctx);
QJS_AOT_STUB JSValue qjs_aot_unwind(JSContext *ctx, JSRegRun *f, JSValue *fr,
                       uint32_t pc, uint32_t *resume_pc);
/* Throw the interpreter's stack-overflow RangeError, so a native entry that
   finds the C stack nearly exhausted fails the way a deep interpreter call
   does. Always returns JS_EXCEPTION. */
QJS_AOT_STUB JSValue qjs_aot_throw_stack_overflow(JSContext *ctx);

/* --- AOT fast-path helpers ------------------------------------------------
 *
 * A template calls the interpreter handler's fast-path predicate with
 * constant operands; a miss falls through to qjs_aot_step at the same pc.
 * qjs_aot_num_fast / qjs_aot_unary_num_fast return an immediate and
 * qjs_aot_own_read_hit a borrowed value, so all three store with AOT_SET_B.
 */

/* The register file holds JSValues at byte offsets; operands are byte offsets. */
#define AOT_REG(fr, off) (*(JSValue *)((uint8_t *)(fr) + (off)))

/* How often a specialised body was refused at entry, and how many exits it
   took, under QJS_AOT_STATS. The unit bumps these directly. */
extern uint64_t qjs_aot_spec_refused, qjs_aot_spec_exits;

#if QJS_DRC
/* Registers do not own in DRC: a store is a plain assignment. */
#define AOT_SET_B(ctx, fr, off, v) (AOT_REG(fr, off) = (v))
#else
/* Registers own: free the old value and duplicate the new one. */
void qjs_aot_set_reg_b(JSContext *ctx, JSValue *fr, int off, JSValue v);
#define AOT_SET_B(ctx, fr, off, v) qjs_aot_set_reg_b(ctx, fr, off, v)
#endif

/* The builtins a unit lowers inline. `qjs_aot_intrinsic_fn(id)` returns the C
   function pointer the builtin's function object holds (`min` and `max` share
   one, told apart by the magic number 0 and 1), or NULL for an unknown id. The
   pointers are the same in every runtime and realm. */
enum {
    QJS_AOT_INTR_SQRT, QJS_AOT_INTR_ABS, QJS_AOT_INTR_FLOOR, QJS_AOT_INTR_CEIL,
    QJS_AOT_INTR_ROUND, QJS_AOT_INTR_SIN, QJS_AOT_INTR_COS, QJS_AOT_INTR_MIN,
    QJS_AOT_INTR_MAX, QJS_AOT_INTR_PARSEINT, QJS_AOT_INTR_STR_CHARCODEAT,
    QJS_AOT_INTR_STR_CODEPOINTAT, QJS_AOT_INTR_STR_CHARAT, QJS_AOT_INTR_CLZ32, QJS_AOT_INTR_IMUL, QJS_AOT_INTR_COUNT,
    /* Not an inline-lowered builtin (no row in the generator's table, outside the unit's pointer table): `Function.prototype.apply`, whose pointer a region compares with to tell the
       builtin from a replaced `apply`. */
    QJS_AOT_INTR_X_FUNC_APPLY = QJS_AOT_INTR_COUNT
};

/* A site's cache of prototype getters by receiver shape (qjs_aot_get_accessor). */
#define QJS_AOT_GETPOLY_N 8

struct JSFunctionBytecode;
/* The same with the function's bytecode instead of its frame, for a body that has none. */
int qjs_aot_object_template_b(JSContext *ctx, struct JSFunctionBytecode *b, int index, JSValue *out);

int qjs_aot_object_fill_b(JSContext *ctx, struct JSFunctionBytecode *b, JSValue obj, JSValue *vals,
                          int n, int ti);

/* The same for a frameless body: `b` is the function's bytecode, whose cache array the body read at entry. */
struct JSFunctionBytecode;

/* Mirror the get_global cell-cache fast path then JS_GetGlobalVar: 0 on
   success with an owned *out, -1 on exception. */
QJS_AOT_STUB int qjs_aot_get_global(JSContext *ctx, int atom, int throwing, JSValue *out);

/* --- AOT typed-region helpers ----------------------------------------------
 *
 * A region carries a value as (double, isint) and boxes only at an exit or a
 * deopt. qjs_aot_fitsi is the shared int-fit rule. Both are static inline so a
 * box in generated code is the test and the constructor, not a call across the
 * unit boundary; the engine keeps its own out-of-line copies.
 */
static inline int qjs_aot_fitsi(double d)
{
    return d >= -2147483648.0 && d <= 2147483647.0 &&
           (double)(int32_t)d == d && !(d == 0.0 && signbit(d));
}

static inline JSValue qjs_aot_box_num(double d, int isint)
{
    if (isint)
        return JS_MKVAL(JS_TAG_INT, (int32_t)d);
    return __JS_NewFloat64(d);
}

int qjs_aot_call_light(JSContext *ctx, JSRegRun *caller_f, int na,
                        JSValue callee, JSValue this_obj, JSValue *argv,
                        JSValue *out);

#endif /* QUICKJS_AOT_RT_H */
