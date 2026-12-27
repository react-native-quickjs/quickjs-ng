/*
 * Evaluation for a debugger that must not change the program (throwOnSideEffect).
 *
 * While rt->forbids_calls is set, a call is refused with an EvalError unless what is called only reads (a builtin on the list, a
 * function of the program without stores and calls) or is named in rt->may_call. js_quiet_expr evaluates the small part of the language that a preview needs: literals, reads, operators, calls of builtins, and
 * arrow functions without calls as their callbacks. A builtin that changes `this` may do so when the object was made by this evaluation. Whatever
 * is not known to be harmless is refused, so V8 allows more: stores to new objects, and functions of the program that call others.
 */

typedef struct JSQuietTable {
    const JSCFunctionListEntry *tab;
    int n;
    const char *reads, *fresh, *changes;   /* names between spaces; "*": all that are in no other list. `fresh`: reads, and the result is new */
    bool regexp;                           /* moves lastIndex */
} JSQuietTable;

enum { JS_QUIET_NO, JS_QUIET_READS, JS_QUIET_FRESH, JS_QUIET_CHANGES, JS_QUIET_REGEXP };

static bool js_quiet_listed(const char *list, const char *name)
{
    const size_t n = strlen(name);
    const char *p = list;

    while (p != NULL && (p = strstr(p, name)) != NULL) {
        if ((p == list || p[-1] == ' ') && (p[n] == ' ' || p[n] == '\0'))
            return true;
        p += n;
    }
    return false;
}

static int js_quiet_kind(JSObject *p)
{
#define T(name) name, countof(name)
    static const JSQuietTable tables[] = {
        { T(js_array_proto_funcs), "at every some reduce reduceRight find findIndex findLast findLastIndex indexOf lastIndexOf includes join toString toLocaleString forEach",
          "concat map filter slice flat flatMap toReversed toSorted toSpliced with keys values entries",
          "fill push pop shift unshift reverse sort splice copyWithin", false },
        { T(js_array_funcs), "isArray", "from of", NULL, false },
        { T(js_object_funcs), "is isExtensible isFrozen isSealed hasOwn getPrototypeOf",
          "keys values entries getOwnPropertyNames getOwnPropertySymbols getOwnPropertyDescriptor getOwnPropertyDescriptors fromEntries create groupBy", NULL, false },
        { T(js_object_proto_funcs), "hasOwnProperty isPrototypeOf propertyIsEnumerable toString toLocaleString valueOf", NULL, NULL, false },
        { T(js_string_funcs), "*", NULL, NULL, false },
        { T(js_string_proto_funcs), "*", "split match matchAll", NULL, false },
        { T(js_number_funcs), "isNaN isFinite isInteger isSafeInteger parseInt parseFloat", NULL, NULL, false },
        { T(js_number_proto_funcs), "*", NULL, NULL, false },
        { T(js_boolean_proto_funcs), "*", NULL, NULL, false },
        { T(js_bigint_funcs), "*", NULL, NULL, false },
        { T(js_bigint_proto_funcs), "*", NULL, NULL, false },
        { T(js_symbol_proto_funcs), "toString valueOf description", NULL, NULL, false },
        { T(js_json_funcs), "stringify", "parse", NULL, false },
        { T(js_map_proto_funcs), "get has size forEach", "keys values entries", "set clear delete", false },
        { T(js_set_proto_funcs), "has size forEach isSubsetOf isSupersetOf isDisjointFrom", "keys values entries union intersection difference symmetricDifference",
          "add clear delete", false },
        { T(js_date_funcs), "now parse UTC", NULL, NULL, false },
        { T(js_date_proto_funcs), "*", NULL,
          "setTime setMilliseconds setUTCMilliseconds setSeconds setUTCSeconds setMinutes setUTCMinutes setHours setUTCHours setDate setUTCDate "
          "setMonth setUTCMonth setFullYear setUTCFullYear setYear", false },
        { T(js_math_funcs), "*", NULL, "random", false },       /* `this` never is a new object there */
        { T(js_reflect_funcs), "has get getPrototypeOf isExtensible", "ownKeys getOwnPropertyDescriptor", NULL, false },
        { T(js_global_funcs), "parseInt parseFloat isNaN isFinite decodeURI decodeURIComponent encodeURI encodeURIComponent escape unescape", NULL, NULL, false },
        { T(js_typed_array_base_funcs), NULL, "from of", NULL, false },
        { T(js_typed_array_base_proto_funcs), "length byteLength byteOffset buffer at every some reduce reduceRight find findIndex findLast findLastIndex indexOf "
          "lastIndexOf includes join toString toLocaleString forEach subarray", "map filter slice toReversed toSorted with keys values entries", NULL, false },
        { T(js_array_buffer_proto_funcs), "byteLength maxByteLength resizable detached slice", NULL, NULL, false },
        { T(js_regexp_proto_funcs), "flags source global ignoreCase multiline dotAll unicode unicodeSets sticky hasIndices toString", NULL, "exec test", true },
    };
#undef T
    /* the constructors: Map also makes a Set */
    void *const fns[] = { js_array_constructor, js_object_constructor, js_string_constructor, js_number_constructor, js_boolean_constructor,
                          js_bigint_constructor, js_symbol_constructor, js_regexp_constructor, js_map_constructor, js_date_constructor,
                          js_typed_array_constructor, js_array_buffer_constructor };
    void *f;
    size_t i;
    int k;

    if (p->class_id != JS_CLASS_C_FUNCTION)
        return JS_QUIET_NO;
    if (p->u.cfunc.cproto == JS_CFUNC_field)
        return JS_QUIET_READS;
    f = (void *)p->u.cfunc.c_function.generic;
    for (i = 0; i < countof(fns); i++)
        if (f == fns[i])
            return fns[i] == (void *)js_object_constructor ? JS_QUIET_READS : JS_QUIET_FRESH;
    for (i = 0; i < countof(tables); i++) {
        const JSQuietTable *t = &tables[i];

        for (k = 0; k < t->n; k++) {
            const JSCFunctionListEntry *e = &t->tab[k];
            const char *name = e->name;

            if (e->magic != p->u.cfunc.magic)
                continue;
            if (e->def_type == JS_DEF_CFUNC ? (void *)e->u.func.cfunc.generic != f :
                (e->def_type != JS_DEF_CGETSET && e->def_type != JS_DEF_CGETSET_MAGIC) || (void *)e->u.getset.get.generic != f)
                continue;
            if (js_quiet_listed(t->changes, name))
                return t->regexp ? JS_QUIET_REGEXP : JS_QUIET_CHANGES;
            if (js_quiet_listed(t->fresh, name))
                return JS_QUIET_FRESH;
            if (js_quiet_listed(t->reads, name) || (t->reads != NULL && t->reads[0] == '*'))
                return JS_QUIET_READS;
            if (t->regexp && name[0] == '[' && e->def_type == JS_DEF_CFUNC)
                return JS_QUIET_REGEXP;    /* [Symbol.match] and the others */
        }
    }
    return JS_QUIET_NO;
}

#if QJS_REGVM
/* Has the function's program only instructions that read, compute, branch, and write its own locals? Property reads can run a getter and operators
   a valueOf, which are calls and looked at as such. A call from the interpreter to another function of the program is not, so there may be none. */
static bool js_quiet_only_reads(JSRuntime *rt, const JSFunctionBytecode *b)
{
    const uint8_t *p = b->regvm_code, *end = p + b->regvm_len;

    if (p == NULL || b->func_kind != JS_FUNC_NORMAL)
        return false;
    for (; p < end; p += 1 + regvm_rop_wsize(rt->regvm_rop_info, *p)) {
        switch (*p) {
        case ROP_load_const: case ROP_load_i8: case ROP_load_i32: case ROP_load_undefined: case ROP_load_null: case ROP_load_true: case ROP_load_false:
        case ROP_load_this: case ROP_load_bigint_i32: case ROP_new_object: case ROP_object_template: case ROP_move: case ROP_get_local: case ROP_put_local:
        case ROP_get_arg: case ROP_put_arg: case ROP_get_var_ref: case ROP_get_global: case ROP_local_uninit: case ROP_local_check:
        case ROP_local_check_init: case ROP_var_ref_check: case ROP_close_local: case ROP_make_closure: case ROP_unary: case ROP_binary:
        case ROP_binary_imm: case ROP_to_number: case ROP_compare: case ROP_get_field: case ROP_get_field2: case ROP_define_field: case ROP_object_fill:
        case ROP_get_private: case ROP_get_element: case ROP_define_element: case ROP_get_length: case ROP_check_ctor: case ROP_check_brand:
        case ROP_branch: case ROP_branch_if: case ROP_branch_if_not: case ROP_return: case ROP_return_undefined: case ROP_throw: case ROP_throw_error:
        case ROP_get_arg_el: case ROP_to_object: case ROP_to_propkey: case ROP_to_propkey2: case ROP_typeof: case ROP_regexp:
        case ROP_get_local_field: case ROP_get_arg_field: case ROP_binary_loc_reg: case ROP_binary_reg_loc: case ROP_binary_loc_loc: case ROP_move_xfer:
        case ROP_put_local_xfer: case ROP_put_arg_xfer: case ROP_get_local_field_0: case ROP_get_local_field_1: case ROP_get_local_field_2:
        case ROP_get_local_field_3: case ROP_get_local_s0: case ROP_get_local_s1: case ROP_get_local_s2: case ROP_get_local_s3: case ROP_put_local_s0:
        case ROP_put_local_s1: case ROP_put_local_s2: case ROP_put_local_s3: case ROP_put_local_xfer_s0: case ROP_put_local_xfer_s1:
        case ROP_put_local_xfer_s2: case ROP_put_local_xfer_s3: case ROP_local_rmw_imm: case ROP_branch_cmp_loc_loc: case ROP_branch_cmp_loc_reg:
        case ROP_branch_cmp_reg_loc: case ROP_branch_cmp_reg_reg: case ROP_local_rmw_branch: case ROP_binary_cpool: case ROP_branch_cmp_reg_reg_s:
        case ROP_binary_imm_s: case ROP_branch_s: case ROP_branch_lt_s: case ROP_branch_nlt_s: case ROP_branch_lte_s: case ROP_branch_nlte_s:
        case ROP_branch_gt_s: case ROP_branch_ngt_s: case ROP_branch_gte_s: case ROP_branch_ngte_s: case ROP_branch_eq_s: case ROP_branch_neq_s:
        case ROP_add_imm_s: case ROP_sub_imm_s: case ROP_add_imm_self_s: case ROP_sub_imm_self_s: case ROP_add_imm_self_branch:
        case ROP_add_imm_self_branch_s: case ROP_mul: case ROP_add: case ROP_sub: case ROP_div: case ROP_mod: case ROP_pow: case ROP_bitand:
        case ROP_bitor: case ROP_bitxor: case ROP_shl: case ROP_sar: case ROP_shr: case ROP_lt: case ROP_lte: case ROP_gt: case ROP_gte: case ROP_eq:
        case ROP_neq: case ROP_strict_eq: case ROP_strict_neq: case ROP_instanceof: case ROP_in: case ROP_neg: case ROP_inc: case ROP_dec: case ROP_not:
        case ROP_to_numeric: case ROP_load_i8_s: case ROP_move_s: case ROP_get_field_own: case ROP_get_field2_own: case ROP_get_field_chain:
        case ROP_get_field_chain_own: case ROP_mul_add: case ROP_mul_sub: case ROP_add_mul: case ROP_sub_mul: case ROP_debug: case ROP_inc_branch_lt:
        case ROP_inc_branch_lt_s: case ROP_slot_get: case ROP_slot_put: case ROP_get_this_field: case ROP_get_this_field2: case ROP_branch_null:
        case ROP_branch_not_null: case ROP_branch_nullish: case ROP_branch_not_nullish: case ROP_post_inc: case ROP_post_dec: case ROP_array_const:
        case ROP_get_arg2: case ROP_get_var_ref_check: case ROP_get_local_check: case ROP_put_local_check: case ROP_imm_imm: case ROP_reg_imm:
        case ROP_shift_bit: case ROP_move2:
            break;
        default:
            return false;
        }
    }
    return true;
}
#endif

/* May this function be called while calls are forbidden? */
static no_inline bool js_quiet_allows(JSRuntime *rt, JSObject *p)
{
    int kind;

    if (rt->current_stack_frame == rt->no_calls || (p != NULL && (p == rt->may_call[0] || p == rt->may_call[1])))
        return true;
    if (p == NULL)
        return false;
#if QJS_REGVM
    if (p->class_id == JS_CLASS_BYTECODE_FUNCTION)
        return js_quiet_only_reads(rt, p->u.func.function_bytecode);
#endif
    kind = js_quiet_kind(p);
    return kind == JS_QUIET_READS || kind == JS_QUIET_FRESH || (kind == JS_QUIET_REGEXP && rt->quiet_regexp);
}

/* From here on every call is one too deep and is looked at. */
static void js_quiet_limits(JSRuntime *rt)
{
    rt->quiet_limit = rt->stack_limit;
    rt->stack_limit = UINTPTR_MAX;
#if QJS_JIT
    if (rt->jit != NULL)
        rt->jit->stack_limit = UINTPTR_MAX;
#endif
}

static void js_quiet_begin(JSRuntime *rt, JSStackFrame *no_calls)
{
    update_stack_limit(rt);
    rt->no_calls = no_calls;
    rt->may_call[0] = rt->may_call[1] = NULL;
    rt->quiet_regexp = false;
    rt->forbids_calls = true;
    js_quiet_limits(rt);
}

static void js_quiet_end(JSRuntime *rt)
{
    rt->forbids_calls = false;
    rt->may_call[0] = rt->may_call[1] = NULL;
    update_stack_limit(rt);
}

static JSValue js_throw_side_effect(JSContext *ctx)
{
    JSRuntime *rt = ctx->rt;
    const bool quiet = rt->forbids_calls;
    JSValue error;

    if (quiet) {                /* so that the error can be made */
        rt->forbids_calls = false;
        update_stack_limit(rt);
    }
    error = JS_MakeError2(ctx, JS_EVAL_ERROR, true, "Possible side-effect in debug-evaluate");
    if (quiet) {                /* nothing runs on its way out either */
        rt->forbids_calls = true;
        js_quiet_limits(rt);
    }
    return JS_IsException(error) ? error : JS_Throw(ctx, error);
}

JSValue JS_EvalFunctionWithoutCalls(JSContext *ctx, JSValue code)
{
    JSRuntime *rt = ctx->rt;
    JSValue ret;

    if (rt->forbids_calls) {
        JS_FreeValue(ctx, code);
        return js_throw_side_effect(ctx);
    }
    js_quiet_begin(rt, rt->current_stack_frame);
    ret = JS_EvalFunction(ctx, code);
    js_quiet_end(rt);
    return ret;
}

#if QJS_EMBED
/* ---- the evaluator ---- */

typedef struct JSQuiet {
    JSContext *ctx;
    const char *p;
    bool (*only_reads)(const char *text);
    bool refused;               /* no exception is pending then */
    int depth;
} JSQuiet;

typedef struct JSQuietValue {
    JSValue v;
    bool fresh;                 /* an object that this evaluation made: nobody else has it */
} JSQuietValue;

#define JS_QUIET_NOWHERE ((JSStackFrame *)(uintptr_t)1)     /* a frame that never runs */
#define JS_QUIET_MAX_LENGTH 1000000
#define JS_QUIET_MAX_ARGS 32

static int js_quiet_expr(JSQuiet *q, int level, JSQuietValue *out);

static int js_quiet_refuse(JSQuiet *q)
{
    q->refused = true;
    return -1;
}

static void js_quiet_space(JSQuiet *q)
{
    while (*q->p == ' ' || *q->p == '\t' || *q->p == '\n' || *q->p == '\r')
        q->p++;
}

static bool js_quiet_eat(JSQuiet *q, char c)
{
    js_quiet_space(q);
    if (*q->p != c)
        return false;
    q->p++;
    return true;
}

static bool js_quiet_in_name(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '$' || (c & 0x80);
}

/* The value of a piece of the source, or of `(piece)`. It is a script of its own and calls nothing but what only reads. */
static JSValue js_quiet_source(JSQuiet *q, const char *start, const char *end, bool brackets)
{
    JSContext *ctx = q->ctx;
    const size_t n = end - start;
    char *text = js_malloc(ctx, n + 3);
    QJSSource source = { .text = text, .name = JS_UNDEFINED, .source_map_url = JS_UNDEFINED, .host_data = JS_UNDEFINED };
    JSValue code;

    if (text == NULL)
        return JS_EXCEPTION;
    snprintf(text, n + 3, brackets ? "(%.*s)" : "%.*s", (int)n, start);
    source.len = strlen(text);
    code = JS_CompileScript(ctx, &source, NULL, JS_EVAL_TYPE_GLOBAL);
    js_free(ctx, text);
    return JS_IsException(code) ? code : JS_EvalFunctionWithoutCalls(ctx, code);
}

static int js_quiet_give(JSQuietValue *out, JSValue v, bool fresh)
{
    out->v = v;
    out->fresh = fresh && JS_IsObject(v);
    return JS_IsException(v) ? -1 : 0;
}

/* Behind the literal that begins at p, or NULL. */
static const char *js_quiet_skip_text(const char *p)
{
    const char quote = *p++;

    for (; *p != quote; p++) {
        if (*p == '\0' || (quote == '`' && p[0] == '$' && p[1] == '{'))
            return NULL;
        if (*p == '\\' && *++p == '\0')
            return NULL;
    }
    return p + 1;
}

static const char *js_quiet_skip_regexp(const char *p)
{
    bool in_class = false;

    for (p++; *p != '/' || in_class; p++) {
        if (*p == '\0' || *p == '\n')
            return NULL;
        if (*p == '\\' && *++p == '\0')
            return NULL;
        in_class = *p == '[' && p[-1] != '\\' ? true : *p == ']' && p[-1] != '\\' ? false : in_class;
    }
    for (p++; js_quiet_in_name(*p); p++)
        ;
    return p;
}

/* An arrow function from here: with simple parameters and an expression without calls. 0: there is none here. */
static int js_quiet_arrow(JSQuiet *q, JSQuietValue *out)
{
    const char *start = q->p, *p = start, *body, *end;
    char *text;
    bool ok;
    int depth = 0;

    if (*p == '(') {
        for (p++; js_quiet_in_name(*p) || *p == ' ' || *p == ','; p++)
            ;
        if (*p++ != ')')
            return 0;
    } else {
        while (js_quiet_in_name(*p))
            p++;
    }
    while (*p == ' ')
        p++;
    if (p == start || p[0] != '=' || p[1] != '>')
        return 0;
    for (p += 2; *p == ' '; p++)
        ;
    if (*p == '{')
        return js_quiet_refuse(q);
    for (body = p; *p != '\0'; p++) {
        if (*p == '\'' || *p == '"') {
            if ((p = js_quiet_skip_text(p)) == NULL)
                return js_quiet_refuse(q);
            p--;
        } else if (*p == '(' || *p == '[' || *p == '{') {
            depth++;
        } else if (*p == ')' || *p == ']' || *p == '}') {
            if (depth-- == 0)
                break;
        } else if (depth == 0 && (*p == ',' || *p == ';')) {
            break;
        }
    }
    end = p;
    text = js_strndup(q->ctx, body, end - body);
    if (text == NULL)
        return -1;
    ok = q->only_reads(text);
    js_free(q->ctx, text);
    if (!ok)
        return js_quiet_refuse(q);
    q->p = end;
    return js_quiet_give(out, js_quiet_source(q, start, end, true), true) < 0 ? -1 : 1;
}

static bool js_quiet_is_regexp(JSValueConst v)
{
    return JS_IsObject(v) && JS_VALUE_GET_OBJ(v)->class_id == JS_CLASS_REGEXP;
}

/* `this_val` is NULL for `new`. */
static int js_quiet_call(JSQuiet *q, JSValueConst func, const JSQuietValue *this_val, bool is_new, int argc, const JSQuietValue *args, JSQuietValue *out)
{
    JSContext *ctx = q->ctx;
    JSRuntime *rt = ctx->rt;
    JSValueConst argv[JS_QUIET_MAX_ARGS], that = this_val ? this_val->v : JS_UNDEFINED;
    JSObject *callback = NULL;
    bool regexp = false, fresh;
    int kind, i;
    double d;
    JSValue ret;

    if (!JS_IsFunction(ctx, func)) {
        JS_ThrowTypeError(ctx, "not a function");
        return -1;
    }
    kind = js_quiet_kind(JS_VALUE_GET_OBJ(func));
    if (JS_VALUE_GET_OBJ(func)->class_id == JS_CLASS_BYTECODE_FUNCTION)
        kind = JS_QUIET_READS;      /* js_quiet_allows looks at it when it is called */
    if (kind == JS_QUIET_NO || rt->forbids_calls)
        return js_quiet_refuse(q);
    if ((kind == JS_QUIET_CHANGES || kind == JS_QUIET_REGEXP) && !(this_val && this_val->fresh))
        return js_quiet_refuse(q);
    regexp = js_quiet_is_regexp(that);
    for (i = 0; i < argc; i++) {
        argv[i] = args[i].v;
        if (js_quiet_is_regexp(argv[i])) {
            if (!args[i].fresh)
                return js_quiet_refuse(q);
            regexp = true;
        } else if (JS_IsFunction(ctx, argv[i])) {
            /* any other callback is looked at when it is called */
            if (args[i].fresh && callback == NULL)
                callback = JS_VALUE_GET_OBJ(argv[i]);
        } else if (JS_IsNumber(argv[i]) && JS_IsString(that)) {
            /* repeat, padStart */
            if (JS_ToFloat64(ctx, &d, argv[i]) == 0 && d > JS_QUIET_MAX_LENGTH)
                return js_quiet_refuse(q);
        }
    }
    if (JS_IsArray(that)) {     /* builtins go through all of it before anybody can stop them */
        uint32_t len = 0;

        if (js_get_length32(ctx, &len, that))
            return -1;
        if (len > JS_QUIET_MAX_LENGTH)
            return js_quiet_refuse(q);
    }
    js_quiet_begin(rt, JS_QUIET_NOWHERE);
    rt->may_call[0] = JS_VALUE_GET_OBJ(func)->class_id == JS_CLASS_BYTECODE_FUNCTION ? NULL : JS_VALUE_GET_OBJ(func);
    rt->may_call[1] = callback;
    rt->quiet_regexp = regexp;
    ret = is_new ? JS_CallConstructor(ctx, func, argc, argv) : JS_Call(ctx, func, that, argc, argv);
    js_quiet_end(rt);
    fresh = kind == JS_QUIET_FRESH || kind == JS_QUIET_REGEXP;
    if (JS_IsObject(ret) && JS_IsObject(that) && JS_VALUE_GET_OBJ(ret) == JS_VALUE_GET_OBJ(that))
        fresh = this_val->fresh;
    return js_quiet_give(out, ret, fresh);
}

static void js_quiet_free(JSQuiet *q, JSQuietValue *vals, int n)
{
    while (n > 0)
        JS_FreeValue(q->ctx, vals[--n].v);
}

/* The arguments from behind the bracket to behind the other one; -1: none are left to free */
static int js_quiet_args(JSQuiet *q, JSQuietValue *args)
{
    int n = 0;

    while (!js_quiet_eat(q, ')')) {
        if (n == JS_QUIET_MAX_ARGS) {
            js_quiet_free(q, args, n);
            return js_quiet_refuse(q);
        }
        if (js_quiet_expr(q, 0, &args[n]) < 0) {
            js_quiet_free(q, args, n);
            return -1;
        }
        n++;
        js_quiet_space(q);
        if (*q->p != ')' && !js_quiet_eat(q, ',')) {
            js_quiet_free(q, args, n);
            return js_quiet_refuse(q);
        }
    }
    return n;
}

/* Reads a property. A getter runs if it is a builtin that only reads. */
static JSValue js_quiet_get(JSQuiet *q, JSValueConst obj, JSAtom atom)
{
    JSRuntime *rt = q->ctx->rt;
    JSValue ret;

    js_quiet_begin(rt, JS_QUIET_NOWHERE);
    ret = JS_GetProperty(q->ctx, obj, atom);
    js_quiet_end(rt);
    return ret;
}

static int js_quiet_array(JSQuiet *q, JSQuietValue *out)
{
    JSContext *ctx = q->ctx;
    JSValue arr = JS_NewArray(ctx);
    JSQuietValue item;
    int64_t n = 0;

    if (JS_IsException(arr))
        return -1;
    while (!js_quiet_eat(q, ']')) {
        if (js_quiet_expr(q, 0, &item) < 0)
            goto fail;
        if (JS_DefinePropertyValueInt64(ctx, arr, n++, item.v, JS_PROP_C_W_E | JS_PROP_THROW) < 0)
            goto fail;
        js_quiet_space(q);
        if (*q->p != ']' && !js_quiet_eat(q, ',')) {
            js_quiet_refuse(q);
            goto fail;
        }
    }
    return js_quiet_give(out, arr, true);
 fail:
    JS_FreeValue(ctx, arr);
    return -1;
}

static int js_quiet_object(JSQuiet *q, JSQuietValue *out)
{
    JSContext *ctx = q->ctx;
    JSValue obj = JS_NewObject(ctx), key;
    JSQuietValue item;
    const char *start;
    JSAtom atom;
    int r;

    if (JS_IsException(obj))
        return -1;
    while (!js_quiet_eat(q, '}')) {
        start = q->p;
        if (*start == '"' || *start == '\'') {
            if ((q->p = js_quiet_skip_text(start)) == NULL) {
                q->p = start;
                goto refuse;
            }
            key = js_quiet_source(q, start, q->p, true);
        } else {
            while (js_quiet_in_name(*q->p))
                q->p++;
            if (q->p == start)
                goto refuse;
            if (*start >= '0' && *start <= '9')
                key = js_quiet_source(q, start, q->p, true);
            else
                key = JS_NewStringLen(ctx, start, q->p - start);
        }
        if (JS_IsException(key))
            goto fail;
        atom = JS_ValueToAtom(ctx, key);
        JS_FreeValue(ctx, key);
        if (atom == JS_ATOM_NULL)
            goto fail;
        if (atom == JS_ATOM___proto__ || !js_quiet_eat(q, ':')) {
            JS_FreeAtom(ctx, atom);
            goto refuse;
        }
        r = js_quiet_expr(q, 0, &item);
        if (r == 0)
            r = JS_DefinePropertyValue(ctx, obj, atom, item.v, JS_PROP_C_W_E | JS_PROP_THROW);
        JS_FreeAtom(ctx, atom);
        if (r < 0)
            goto fail;
        js_quiet_space(q);
        if (*q->p != '}' && !js_quiet_eat(q, ','))
            goto refuse;
    }
    return js_quiet_give(out, obj, true);
 refuse:
    js_quiet_refuse(q);
 fail:
    JS_FreeValue(ctx, obj);
    return -1;
}

static int js_quiet_primary(JSQuiet *q, JSQuietValue *out)
{
    static const char keywords[] = "function class async await yield import super new delete void typeof in instanceof if for while do switch try throw return "
                                   "var let const with debugger break continue";
    const char *start, *end = NULL;
    char name[16];
    int r;

    js_quiet_space(q);
    start = q->p;
    if (*start == '(' || js_quiet_in_name(*start)) {
        r = js_quiet_arrow(q, out);
        if (r != 0)
            return r < 0 ? -1 : 0;
    }
    if (js_quiet_eat(q, '(')) {
        if (js_quiet_expr(q, 0, out) < 0)
            return -1;
        if (js_quiet_eat(q, ')'))
            return 0;
        JS_FreeValue(q->ctx, out->v);
        return js_quiet_refuse(q);
    }
    if (js_quiet_eat(q, '['))
        return js_quiet_array(q, out);
    if (js_quiet_eat(q, '{'))
        return js_quiet_object(q, out);
    if (*start == '"' || *start == '\'' || *start == '`') {
        end = js_quiet_skip_text(start);
    } else if (*start == '/' && start[1] != '/' && start[1] != '*') {
        end = js_quiet_skip_regexp(start);
    } else if ((*start >= '0' && *start <= '9') || (*start == '.' && start[1] >= '0' && start[1] <= '9')) {
        for (end = start; js_quiet_in_name(*end) || (*end == '.' && !(end[1] == '.' || (end[1] >= 'a' && end[1] <= 'z' && end[1] != 'e'))) ||
             ((*end == '+' || *end == '-') && (end[-1] == 'e' || end[-1] == 'E') && !(start[0] == '0' && (start[1] | 32) == 'x')); end++)
            ;
    } else if (js_quiet_in_name(*start)) {
        for (end = start; js_quiet_in_name(*end); end++)
            ;
        if (end - start < (int)sizeof(name)) {
            memcpy(name, start, end - start);
            name[end - start] = '\0';
            if (js_quiet_listed(keywords, name))
                return js_quiet_refuse(q);
        }
    }
    if (end == NULL)
        return js_quiet_refuse(q);
    q->p = end;
    return js_quiet_give(out, js_quiet_source(q, start, end, true), *start == '/');
}

/* `new` has been read. */
static int js_quiet_new(JSQuiet *q, JSQuietValue *out)
{
    JSQuietValue func, args[JS_QUIET_MAX_ARGS];
    const char *start;
    int n = 0, r;

    js_quiet_space(q);
    start = q->p;
    while (js_quiet_in_name(*q->p))
        q->p++;
    if (q->p == start || (*start >= '0' && *start <= '9'))
        return js_quiet_refuse(q);
    js_quiet_space(q);
    if (*q->p == '.' || *q->p == '[' || *q->p == '`')
        return js_quiet_refuse(q);
    if (js_quiet_give(&func, js_quiet_source(q, start, q->p, true), false) < 0)
        return -1;
    if (js_quiet_eat(q, '('))
        n = js_quiet_args(q, args);
    r = n < 0 ? -1 : js_quiet_call(q, func.v, NULL, true, n, args, out);
    js_quiet_free(q, args, n);
    JS_FreeValue(q->ctx, func.v);
    return r;
}

static int js_quiet_postfix(JSQuiet *q, JSQuietValue *out)
{
    JSContext *ctx = q->ctx;
    JSQuietValue self = { JS_UNDEFINED, false }, next, args[JS_QUIET_MAX_ARGS], key;
    const char *start;
    JSAtom atom;
    int n, r;

    js_quiet_space(q);
    if (!strncmp(q->p, "new", 3) && !js_quiet_in_name(q->p[3])) {
        q->p += 3;
        if (js_quiet_new(q, out) < 0)
            return -1;
    } else if (js_quiet_primary(q, out) < 0) {
        return -1;
    }
    for (;;) {
        js_quiet_space(q);
        if (*q->p == '.' || *q->p == '[') {
            if (*q->p++ == '.') {
                js_quiet_space(q);
                for (start = q->p; js_quiet_in_name(*q->p); q->p++)
                    ;
                if (q->p == start) {
                    js_quiet_refuse(q);
                    goto fail;
                }
                atom = JS_NewAtomLen(ctx, start, q->p - start);
            } else {
                if (js_quiet_expr(q, 0, &key) < 0)
                    goto fail;
                if (JS_IsObject(key.v) || !js_quiet_eat(q, ']')) {
                    JS_FreeValue(ctx, key.v);
                    js_quiet_refuse(q);
                    goto fail;
                }
                atom = JS_ValueToAtom(ctx, key.v);
                JS_FreeValue(ctx, key.v);
            }
            if (atom == JS_ATOM_NULL)
                goto fail;
            r = js_quiet_give(&next, js_quiet_get(q, out->v, atom), false);
            JS_FreeAtom(ctx, atom);
            if (r < 0)
                goto fail;
            JS_FreeValue(ctx, self.v);
            self = *out;
            *out = next;
        } else if (*q->p == '(') {
            q->p++;
            n = js_quiet_args(q, args);
            if (n < 0)
                goto fail;
            r = js_quiet_call(q, out->v, &self, false, n, args, &next);
            js_quiet_free(q, args, n);
            if (r < 0)
                goto fail;
            JS_FreeValue(ctx, self.v);
            JS_FreeValue(ctx, out->v);
            self.v = JS_UNDEFINED;
            self.fresh = false;
            *out = next;
        } else if (*q->p == '`' || (q->p[0] == '?' && q->p[1] == '.') || (q->p[0] == '+' && q->p[1] == '+') || (q->p[0] == '-' && q->p[1] == '-')) {
            js_quiet_refuse(q);
            goto fail;
        } else {
            JS_FreeValue(ctx, self.v);
            return 0;
        }
    }
 fail:
    JS_FreeValue(ctx, self.v);
    JS_FreeValue(ctx, out->v);
    return -1;
}

/* `text` is an arrow function: what the engine calls for its operands has to be a builtin that only reads. Takes the operands. */
static int js_quiet_operate(JSQuiet *q, const char *text, int n, JSQuietValue *vals, JSQuietValue *out)
{
    JSContext *ctx = q->ctx;
    JSRuntime *rt = ctx->rt;
    JSValueConst argv[2] = { vals[0].v, n > 1 ? vals[1].v : JS_UNDEFINED };
    JSValue f = js_quiet_source(q, text, text + strlen(text), true), ret = JS_EXCEPTION;

    if (!JS_IsException(f)) {
        js_quiet_begin(rt, JS_QUIET_NOWHERE);
        rt->may_call[0] = JS_VALUE_GET_OBJ(f);
        ret = JS_Call(ctx, f, JS_UNDEFINED, n, argv);
        js_quiet_end(rt);
        JS_FreeValue(ctx, f);
    }
    js_quiet_free(q, vals, n);
    return js_quiet_give(out, ret, false);
}

static int js_quiet_unary(JSQuiet *q, JSQuietValue *out)
{
    static const char *const texts[] = { "a=>!a", "a=>-a", "a=>+a", "a=>~a" };
    static const char ops[] = "!-+~";
    const char *at;
    JSQuietValue v;

    js_quiet_space(q);
    if (*q->p != '\0' && (at = strchr(ops, *q->p)) != NULL) {
        if (q->p[1] == *q->p && *q->p != '!')
            return js_quiet_refuse(q);          /* ++a */
        q->p++;
        if (js_quiet_unary(q, &v) < 0)
            return -1;
        return js_quiet_operate(q, texts[at - ops], 1, &v, out);
    }
    if (!strncmp(q->p, "typeof", 6) && !js_quiet_in_name(q->p[6])) {
        q->p += 6;
        if (js_quiet_unary(q, &v) < 0)
            return -1;
        return js_quiet_operate(q, "a=>typeof a", 1, &v, out);
    }
    return js_quiet_postfix(q, out);
}

/* Operators of `level` and above. Those that may leave an operand out (&&, ||, ??, ?:) are refused, as is every assignment. */
static int js_quiet_expr(JSQuiet *q, int level, JSQuietValue *out)
{
    static const struct { const char *op; int level; } ops[] = {
        { "===", 4 }, { "!==", 4 }, { ">>>", 6 }, { "**", 9 }, { "==", 4 }, { "!=", 4 }, { "<=", 5 }, { ">=", 5 }, { "<<", 6 }, { ">>", 6 },
        { "+", 7 }, { "-", 7 }, { "*", 8 }, { "/", 8 }, { "%", 8 }, { "<", 5 }, { ">", 5 }, { "&", 3 }, { "^", 2 }, { "|", 1 },
    };
    JSQuietValue v[2];
    char text[24];
    size_t i, n;

    if (++q->depth > 200 || js_check_stack_overflow(q->ctx->rt, 0))
        return js_quiet_refuse(q);
    if (js_quiet_unary(q, out) < 0)
        return -1;
    for (;;) {
        js_quiet_space(q);
        for (i = 0; i < countof(ops) && strncmp(q->p, ops[i].op, strlen(ops[i].op)); i++)
            ;
        if (i == countof(ops) || ops[i].level < level) {
            if (*q->p == '=' || *q->p == '?')
                break;
            q->depth--;
            return 0;
        }
        n = strlen(ops[i].op);
        if (q->p[n] == '=' || (n == 1 && (*q->p == '&' || *q->p == '|') && q->p[1] == *q->p) || (*q->p == '/' && (q->p[1] == '/' || q->p[1] == '*')))
            break;
        q->p += n;
        v[0] = *out;
        if (js_quiet_expr(q, ops[i].level + (ops[i].level != 9), &v[1]) < 0) {
            JS_FreeValue(q->ctx, v[0].v);
            return -1;
        }
        snprintf(text, sizeof(text), "(a,b)=>a %s b", ops[i].op);
        if (js_quiet_operate(q, text, 2, v, out) < 0)
            return -1;
    }
    JS_FreeValue(q->ctx, out->v);
    return js_quiet_refuse(q);
}

/* `text` has no mistakes. `only_reads` says of an expression that it has no calls, stores or statements. */
JSValue JS_EvalQuietly(JSContext *ctx, const char *text, bool (*only_reads)(const char *text))
{
    JSQuiet q = { ctx, text, only_reads, false, 0 };
    JSQuietValue v;

    js_quiet_space(&q);
    if (*q.p != '{' && js_quiet_expr(&q, 0, &v) == 0) {
        while (js_quiet_eat(&q, ';'))
            ;
        js_quiet_space(&q);
        if (*q.p == '\0')
            return v.v;
        JS_FreeValue(ctx, v.v);
        q.refused = true;
    } else if (*text == '{') {
        q.refused = true;
    }
    return q.refused || !JS_HasException(ctx) ? js_throw_side_effect(ctx) : JS_EXCEPTION;
}
#endif /* QJS_EMBED */
