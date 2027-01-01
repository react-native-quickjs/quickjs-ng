/*
 * Code compiled ahead of time: using the file.
 */

static uint8_t *REGVM_CC regvm_t_image(REGVM_ARGS);
static const regvm_handler regvm_image_table[256] = { JT64(regvm_t_image), JT64(regvm_t_image), JT64(regvm_t_image), JT64(regvm_t_image) };

static void jit_compile_all(JSJit *J);
static int im_only(const JSJit *J) { return QJS_JIT_AHEAD || (J->image != NULL && J->image->only); }

/* ---- the functions of the program ---- */

/* May the function still get code from the file? */
static int im_wants(const JSJitImage *M, const JSFunctionBytecode *b)
{
    const JSImNode *n;

    if (M == NULL || b->jit_no == 0)
        return 0;
    n = &M->node[b->jit_no - 1];
    return n->npiece != 0 && M->ok[b->jit_no - 1] != 2 && M->calls[b->jit_no - 1] < IM_TRIES && M->used[n->piece] < IM_TIMES;
}

/* Have the function look for its code when it is called, or not any more. */
static void im_look_for(JSJitImage *M, JSFunctionBytecode *b, int may)
{
    if (may && im_wants(M, b)) {
        b->jit_tab = regvm_image_table;
        b->jit_first = 1;
        b->regvm_light_fast = 0;            /* the interpreter's calls look at jit_first on the way they take then */
    } else if (b->jit_first) {
        b->jit_first = 0;
        b->regvm_light_fast = REGVM_LIGHT_OPEN(b, b->regvm_light && (b->regvm_pic != NULL || b->regvm_pic_count == 0));
    }
}

static void im_is(JSJitImage *M, uint32_t no, JSFunctionBytecode *b)
{
    if (M->fn[no] != NULL && M->fn[no] != b)
        M->fn[no]->jit_no = 0;
    if (b->jit_no != 0)
        M->fn[b->jit_no - 1] = NULL;
    M->fn[no] = b;
    M->ok[no] = 0;
    M->was[no] = 1;
    b->jit_no = no + 1;
}

/* A function got its instructions: see im_save_fn. */
static void im_load_fn(JSJitImage *M, JSFunctionBytecode *b)
{
    const JSImNode *n;
    uint32_t i, key;

    if (b->jit_no == 0) {
        uint32_t again = M->h->nroot;

        key = im_root_key(b->realm->rt, b);
        /* of several that look the same, the next one that was not here yet; else one that is gone */
        for (i = 0; i < M->h->nroot && (M->node[i].key != key || M->was[i]); i++)
            if (M->node[i].key == key && M->fn[i] == NULL && again == M->h->nroot)
                again = i;
        if (i == M->h->nroot)
            i = again;
        if (i == M->h->nroot)
            return;
        im_is(M, i, b);
    }
    n = &M->node[b->jit_no - 1];
    for (i = 0; i < n->n; i++) {
        JSFunctionBytecode *c;

        key = M->node[n->first + i].key;
        if (key >= (uint32_t)b->cpool_count || JS_VALUE_GET_TAG(b->cpool[key]) != JS_TAG_FUNCTION_BYTECODE)
            continue;
        c = JS_VALUE_GET_PTR(b->cpool[key]);
        if (c->jit_no == n->first + i + 1)
            continue;
        im_is(M, n->first + i, c);
        if (c->regvm_code != NULL) {
            im_load_fn(M, c);
            im_look_for(M, c, 1);
        }
    }
}

/* The function is being freed. */
static void js_jit_gone(JSRuntime *rt, JSFunctionBytecode *b)
{
    JSJit *J = rt->jit;

    if (J == NULL)
        return;
    if (!QJS_JIT_AHEAD && J->save != NULL && b->jit_no <= J->save->ntree)
        J->save->tree[b->jit_no - 1].b = NULL;
    if (J->image != NULL && b->jit_no <= J->image->h->nnode && J->image->fn[b->jit_no - 1] == b)
        J->image->fn[b->jit_no - 1] = NULL;
    b->jit_no = 0;
}

/* ---- entities ---- */

/* The function in which function `no` is written is there without its instructions, so `no` is not. Code that the first is built into passes the check
   for it from its first call on and makes `no` then, so nothing may stand in for `no`. */
static void im_whole_maker(JSJitImage *M, uint32_t no)
{
    uint32_t i;

    for (i = 0; i < M->h->nnode; i++)
        if (no - M->node[i].first < M->node[i].n) {
            if (M->fn[i] != NULL && M->fn[i]->is_lazy)
                jit_whole_fn(M->ctx, M->fn[i]);
            return;
        }
}

#define IM_NONE (~(uint64_t)0)

static uint64_t im_get(JSJitImage *M, uint32_t e);

static int im_is_shape(const JSJitImage *M, uint32_t e) { return M->ent[e].op == IE_SH0 || M->ent[e].op == IE_SHADD || M->ent[e].op == IE_SHOF; }

static JSObject *im_obj(JSJitImage *M, uint32_t e)
{
    uint64_t v = im_get(M, e);

    return v == IM_NONE || M->ent[e].op == IE_SELFFN || M->ent[e].op == IE_FN || JS_VALUE_GET_TAG(im_bits(v)) != JS_TAG_OBJECT || v < 4096 ?
           NULL : JS_VALUE_GET_OBJ(im_bits(v));
}

static JSAtom im_atom(JSJitImage *M, uint32_t ref)
{
    uint32_t no = ref >> 2;
    uint64_t v;

    switch (ref & 3) {
    case IA_STR: return no != 0 && no <= M->h->natom ? M->atom[no - 1] : JS_ATOM_NULL;
    case IA_FIXED: return no < JS_ATOM_END ? no : JS_ATOM_NULL;
    case IA_INT: return __JS_AtomFromUInt32(no);
    }
    v = im_get(M, no);
    return v == IM_NONE || JS_VALUE_GET_TAG(im_bits(v)) != JS_TAG_SYMBOL ? JS_ATOM_NULL : js_get_atom_index(M->ctx->rt, JS_VALUE_GET_PTR(im_bits(v)));
}

/* A property, which the engine makes now if it makes it when it is first asked for. */
static JSShapeProperty *im_own(JSContext *ctx, JSObject *p, JSAtom a, JSPlace *pr)
{
    JSShapeProperty *prs = find_own_property(pr, p, a);

    if (prs != NULL && (prs->flags & JS_PROP_TMASK) == JS_PROP_AUTOINIT) {
        if (JS_AutoInitProperty(ctx, p, a, js_place_wide(*pr), prs)) {
            JS_FreeValue(ctx, JS_GetException(ctx));
            return NULL;
        }
        prs = find_own_property(pr, p, a);
    }
    return prs;
}

/* Is the shape of `p` like `sh`? What the engine makes when it is first asked for had been made when the file was: if that is all that is
   different it is made now. */
static int im_like_shape(JSContext *ctx, JSObject *p, JSShape *sh)
{
    int i, n = JS_SHAPE(p)->prop_count, wait = 0;
    JSPlace pr;

    if (n != sh->prop_count || JS_SHAPE(p)->proto != sh->proto)
        return 0;
    for (i = 0; i < n; i++) {
        const JSShapeProperty *a = &get_shape_prop(JS_SHAPE(p))[i], *b = &get_shape_prop(sh)[i];

        if (a->atom != b->atom)
            return 0;
        if (a->flags != b->flags) {
            if ((a->flags & JS_PROP_TMASK) != JS_PROP_AUTOINIT || (a->flags & ~JS_PROP_TMASK) != b->flags)
                return 0;
            wait = 1;
        }
    }
    for (i = 0; i < n && wait; i++)
        if (get_shape_prop(JS_SHAPE(p))[i].flags != get_shape_prop(sh)[i].flags && im_own(ctx, p, get_shape_prop(JS_SHAPE(p))[i].atom, &pr) == NULL)
            return 0;
    regvm_shape_hashify(ctx->rt, JS_SHAPE(p), true);
    return JS_SHAPE(p)->is_hashed && im_same_shape(JS_SHAPE(p), sh);
}

/* The value is held as long as the code is, for the code names it. */
static uint64_t im_hold(JSJitImage *M, JSValue v, int tag)
{
    uint64_t r;

    if (JS_VALUE_GET_TAG(v) != tag || !jit_ref(M->ctx->rt, &M->job->co->refs, v))
        return IM_NONE;
    if (tag == JS_TAG_OBJECT)
        jit_self_name(M->ctx, JS_VALUE_GET_OBJ(v));
    memcpy(&r, &v, sizeof(r));
    return r;
}

/* Shapes that are not there yet are made: the objects of the program will find them the way they find any other. */
static JSShape *im_empty_shape(JSContext *ctx, JSObject *proto, uint32_t size, uint32_t cls, uint32_t room, uint32_t at)
{
    JSRuntime *rt = ctx->rt;
    uint32_t h = shape_initial_hash(proto, cls, room);
    JSShape *sh;

    for (sh = rt->shape_hash[get_shape_hash(h, rt->shape_hash_bits)]; sh != NULL; sh = sh->shape_hash_next)
        if (sh->hash == h && sh->proto == proto && sh->class_id == cls && sh->room == room && sh->props_at == at && sh->prop_count == 0 && !gcp_gone(rt, sh) && (size == 0 || (uint32_t)sh->prop_size == size))
            return js_dup_shape(sh);
    if (cls != JS_CLASS_OBJECT && size != 0 && size != room)
        return NULL;
    return js_new_shape3(ctx, proto, JS_PROP_INITIAL_HASH_SIZE, cls != JS_CLASS_OBJECT ? (int)room : size != 0 ? (int)size : JS_PROP_INITIAL_SIZE, cls, at);
}

static JSShape *im_next_shape(JSContext *ctx, JSShape *sh, JSAtom atom, int flags)
{
    JSRuntime *rt = ctx->rt;
    JSShape *n = find_hashed_shape_prop(rt, sh, atom, flags, js_shape_room(sh));

    if (n != NULL)
        return js_dup_shape(n);
    n = js_clone_shape(ctx, sh);
    if (n == NULL)
        return NULL;
    n->parent = js_dup_shape(sh);
    n->is_hashed = true;
    js_shape_hash_link(rt, n);
    if (add_shape_property(ctx, &n, NULL, atom, flags) != 0) {
        js_free_shape(rt, n);
        return NULL;
    }
    return n;
}

/* The same with room for exactly `size` fields: the objects that get there are given that. */
static JSShape *im_sized_shape(JSContext *ctx, JSShape *sh, JSAtom atom, int flags, uint32_t size, uint32_t outgrown)
{
    JSRuntime *rt = ctx->rt;
    uint32_t h = shape_hash(sh->hash, atom, flags), n = (uint32_t)sh->prop_count, i, hash = JS_PROP_INITIAL_HASH_SIZE;
    JSShape *s;

    for (s = rt->shape_hash[get_shape_hash(h, rt->shape_hash_bits)]; s != NULL; s = s->shape_hash_next) {
        if (s->hash != h || s->proto != sh->proto || (uint32_t)s->prop_count != n + 1 || (uint32_t)s->prop_size != size || s->class_id != sh->class_id || s->room != sh->room ||
            s->props_at != ((sh->props_at & ~1u) | outgrown) || gcp_gone(rt, s) ||
            get_shape_prop(s)[n].atom != atom || get_shape_prop(s)[n].flags != flags)
            continue;
        for (i = 0; i < n && get_shape_prop(s)[i].atom == get_shape_prop(sh)[i].atom && get_shape_prop(s)[i].flags == get_shape_prop(sh)[i].flags; i++)
            ;
        if (i == n)
            return js_dup_shape(s);
    }
    if (size <= n || (!outgrown && size > js_shape_room(sh)))
        return NULL;
    while (hash < size)
        hash *= 2;
    s = js_new_shape_body(ctx, sh->proto, (int)hash, (int)size, sh->class_id, sh->props_at & ~1u);
    if (s != NULL) {
        s->room = sh->room;
        s->props_at = (uint16_t)((sh->props_at & ~1u) | outgrown);
        s->hash = shape_first_hash(s);
        s->is_hashed = true;
        js_shape_hash_link(rt, s);
    }
    for (i = 0; i <= n && s != NULL; i++)
        if (add_shape_property(ctx, &s, NULL, i < n ? get_shape_prop(sh)[i].atom : atom, i < n ? (int)get_shape_prop(sh)[i].flags : flags) != 0) {
            js_free_shape(rt, s);
            s = NULL;
        }
    return s;
}

static uint64_t im_nowhere[16];     /* zeros, for code that finds nothing where it looks */

static uint64_t im_find_ent(JSJitImage *M, uint32_t no)
{
    const JSImEnt *e = &M->ent[no];
    JSContext *ctx = M->ctx;
    JSRuntime *rt = ctx->rt;
    JSJit *J = rt->jit;
    JSShapeProperty *prs;
    JSPlace pr;
    JSObject *p;
    JSShape *sh;
    uint64_t v;
    JSAtom a;
    int32_t s;

    switch (e->op) {
    case IE_LAY:
        v = im_lay(&M->job->lay, e->a);
        if (e->a == 3 && v != 0)
            im_hold(M, JIT_OBJVAL(M->job->lay.fn_apply), JS_TAG_OBJECT);
        return v != 0 ? v : IM_NONE;
    case IE_FN:
        if (e->a < M->h->nnode && M->fn[e->a] == NULL)
            im_whole_maker(M, e->a);
        return e->a < M->h->nnode && M->fn[e->a] != NULL && M->fn[e->a]->realm == ctx && jit_ref(rt, &M->job->co->refs, JIT_BCVAL(M->fn[e->a])) ?
               (uint64_t)(uintptr_t)M->fn[e->a] : IM_NONE;
    case IE_SELFFN: case IE_SELF:
        if (J->ctx != ctx)
            js_jit_selfs_init(J, ctx);
        if (e->a >= SELF_COUNT || jit_bc_of(J->selfs[e->a]) == NULL)
            return IM_NONE;
        v = im_hold(M, J->selfs[e->a], JS_TAG_OBJECT);
        return e->op == IE_SELF || v == IM_NONE ? v : (uint64_t)(uintptr_t)jit_bc_of(J->selfs[e->a]);
    case IE_ONLY: {
        const JSFunctionBytecode *b;

        if ((v = im_get(M, e->a)) == IM_NONE || (M->ent[e->a].op != IE_FN && M->ent[e->a].op != IE_SELFFN))
            return IM_NONE;
        b = (const JSFunctionBytecode *)(uintptr_t)v;
        if (rt->jit->stats > 3 && (b->jit_clos != 1 || b->jit_self == NULL)) {
            char name[64];
            JIT_SAY("jit: only: %s has %d function objects, known %d\n", JS_AtomGetStrRT(rt, name, 64, b->func_name), b->jit_clos, b->jit_self != NULL);
        }
        return b->jit_clos == 1 && js_jit_only(rt, b) != NULL ? im_hold(M, JIT_OBJVAL(b->jit_self), JS_TAG_OBJECT) : IM_NONE;
    }
    case IE_GOBJ: return im_hold(M, ctx->global_obj, JS_TAG_OBJECT);
    case IE_GVOBJ: return im_hold(M, ctx->global_var_obj, JS_TAG_OBJECT);
    case IE_FPROTO: return im_hold(M, ctx->function_proto, JS_TAG_OBJECT);
    case IE_CPROTO: return e->a < (uint32_t)rt->class_count ? im_hold(M, ctx->class_proto[e->a], JS_TAG_OBJECT) : IM_NONE;
    case IE_CELL: case IE_CELLV: {
        JSVarRef *vr;

        p = im_obj(M, e->a);
        if (p == NULL || jit_bc_of(JIT_OBJVAL(p)) == NULL || p->u.func.var_refs == NULL ||
            e->b >= (uint32_t)p->u.func.function_bytecode->closure_var_count || (vr = p->u.func.var_refs[e->b]) == NULL || !vr->is_detached ||
            vr->pvalue != &vr->value)
            return IM_NONE;
        return e->op == IE_CELL ? (uint64_t)(uintptr_t)&vr->value : im_hold(M, vr->value, e->x);
    }
    case IE_PROP: case IE_GETTER: case IE_SETTER:
        p = im_obj(M, e->a);
        a = im_atom(M, e->b);
        if (p == NULL || a == JS_ATOM_NULL || (prs = im_own(ctx, p, a, &pr)) == NULL)
            return IM_NONE;
        if (e->op == IE_GETTER)
            return (prs->flags & JS_PROP_TMASK) == JS_PROP_GETSET && js_place_wide(pr)->u.getset->getter != NULL ?
                   im_hold(M, JIT_OBJVAL(js_place_wide(pr)->u.getset->getter), JS_TAG_OBJECT) : IM_NONE;
        if (e->op == IE_SETTER)
            return (prs->flags & JS_PROP_TMASK) == JS_PROP_GETSET && js_place_wide(pr)->u.getset->setter != NULL ?
                   im_hold(M, JIT_OBJVAL(js_place_wide(pr)->u.getset->setter), JS_TAG_OBJECT) : IM_NONE;
        return (prs->flags & JS_PROP_TMASK) == JS_PROP_NORMAL ? im_hold(M, js_place_get(pr), e->x) : IM_NONE;
    case IE_ELEM:
        p = im_obj(M, e->a);
        return p != NULL && JO_W(p)->fast_array && JS_CLASS(p) == JS_CLASS_ARRAY && JS_ARR_GENERIC(p) && e->b < p->u.array.count ?
               im_hold(M, p->u.array.u.values[e->b], e->x) : IM_NONE;
    case IE_PROTO:
        p = im_obj(M, e->a);
        return p != NULL && JS_SHAPE(p)->proto != NULL ? im_hold(M, JIT_OBJVAL(JS_SHAPE(p)->proto), JS_TAG_OBJECT) : IM_NONE;
    case IE_HOME:
        p = im_obj(M, e->a);
        return p != NULL && jit_bc_of(JIT_OBJVAL(p)) != NULL && p->u.func.home_object != NULL ?
               im_hold(M, JIT_OBJVAL(p->u.func.home_object), JS_TAG_OBJECT) : IM_NONE;
    case IE_POOL: {
        const JSFunctionBytecode *b;

        if (e->a >= M->h->nent || M->ent[e->a].op != IE_FN || (v = im_get(M, e->a)) == IM_NONE)
            return IM_NONE;
        b = (const JSFunctionBytecode *)(uintptr_t)v;
        return e->b < (uint32_t)b->cpool_count ? im_hold(M, b->cpool[e->b], e->x) : IM_NONE;
    }
    case IE_ATOMV:
        if ((a = im_atom(M, e->b)) == JS_ATOM_NULL)
            return IM_NONE;
        return e->x ? a : __JS_AtomIsTaggedInt(a) || rt->atom_array[a]->atom_type != JS_ATOM_TYPE_STRING ? IM_NONE :
                          im_hold(M, JS_MKPTR(JS_TAG_STRING, rt->atom_array[a]), JS_TAG_STRING);
    case IE_SH0: case IE_SHADD:
        if (e->op == IE_SH0) {
            p = e->a != 0 ? im_obj(M, e->a) : NULL;
            if (e->a != 0 && p == NULL)
                return IM_NONE;
            {
                const uint32_t cls = e->b & 0xffff, room = e->b >> 16 & 0x7fff;
                const int narrow = e->b >> 31;

                sh = room > JS_OBJ_LEARNED_INLINE_MAX || cls >= JS_CLASS_INIT_COUNT || (narrow && !(js_object_props_at(rt, (JSClassID)cls) & 2)) ? NULL :
                     im_empty_shape(ctx, p, e->size, cls, room, (uint32_t)js_object_body_size((JSClassID)cls) | (narrow ? 2 : 0));
            }
        } else {
            a = im_atom(M, e->b);
            if (e->a >= no || (M->ent[e->a].op != IE_SH0 && M->ent[e->a].op != IE_SHADD) || (v = im_get(M, e->a)) == IM_NONE || a == JS_ATOM_NULL)
                return IM_NONE;
            sh = im_next_shape(ctx, (JSShape *)(uintptr_t)v, a, e->x & 0x7f);
            if (sh != NULL && e->size != 0 && ((uint32_t)sh->prop_size != e->size || JS_SHAPE_OUTGROWN(sh) != e->x >> 7)) {
                js_free_shape(rt, sh);
                sh = im_sized_shape(ctx, (JSShape *)(uintptr_t)v, a, e->x & 0x7f, e->size, e->x >> 7);
            }
        }
        if (sh == NULL) {
            JS_FreeValue(ctx, JS_GetException(ctx));
            return IM_NONE;
        }
        s = sh->is_hashed && (e->size == 0 || sh->prop_size == e->size) ? take_shape(ctx, M->job, sh) : -1;
        js_free_shape(rt, sh);
        return s >= 0 ? (uint64_t)(uintptr_t)sh : IM_NONE;
    case IE_SHOF:
        p = im_obj(M, e->a);
        if (e->b >= no || (M->ent[e->b].op != IE_SH0 && M->ent[e->b].op != IE_SHADD) || (v = im_get(M, e->b)) == IM_NONE)
            return IM_NONE;
        if (p == NULL && e->a < no && M->seen[e->a] == M->stamp && M->late[e->a]) {
            /* other objects may have this shape before a is there, and code makes such objects: it needs the real one */
            M->anylate = 1;
            return v;
        }
        if (p == NULL)
            return IM_NONE;
        if (!im_like_shape(ctx, p, (JSShape *)(uintptr_t)v))
            return e->x ? v : IM_NONE;
        return take_shape(ctx, M->job, JS_SHAPE(p)) >= 0 ? (uint64_t)(uintptr_t)JS_SHAPE(p) : IM_NONE;
    case IE_GSLOT:
        a = im_atom(M, e->a);
        pr = a != JS_ATOM_NULL ? jit_global_slot(ctx, M->job, a, 0) : NULL;
        return pr != NULL ? (uint64_t)(uintptr_t)&js_place_wide(pr)->u.value : IM_NONE;
    case IE_CFN:
        p = im_obj(M, e->a);
        return p != NULL && JS_CLASS(p) == JS_CLASS_C_FUNCTION ? (uint64_t)(uintptr_t)&p->u.cfunc.c_function : IM_NONE;
#if QJS_EMBED
    case IE_HOST:
        /* where the function has no such entry the code finds no address, and makes the ordinary call */
        p = im_obj(M, e->a);
        if (p == NULL || JS_CLASS(p) != JS_CLASS_HOST_FUNCTION)
            return IM_NONE;
        return p->u.host_fn.realm == ctx && p->u.host_fn.fn != NULL && e->x >> 2 < p->u.host_fn.fn->n_fast && im_host_types(p->u.host_fn.fn, e->x >> 2) == e->b ?
               (uint64_t)(uintptr_t)im_host(p, e->x) : (uint64_t)(uintptr_t)im_nowhere;
#endif
    case IE_YSITE:
        if (e->a >= no || !im_is_shape(M, e->a) || (v = im_get(M, e->a)) == IM_NONE)
            return IM_NONE;
        s = (uint16_t)qjs_y_site_assign(ctx->rt->nursery, (JSShape *)(uintptr_t)v);
        return s == 0 ? IM_NONE : e->x ? (uint64_t)(uintptr_t)&ctx->rt->nursery->site[s] : (uint64_t)s;
    default:
        return IM_NONE;
    }
}

/* Does it wait for a function that has no objects yet? */
static int im_is_late(const JSJitImage *M, uint32_t no)
{
    const JSImEnt *e = &M->ent[no];
    int up = 0;

    switch (e->op) {
    case IE_FN: return e->a < M->h->nnode && M->fn[e->a] == NULL;
    case IE_ONLY:
        if (M->ent[e->a].op != IE_FN || M->ent[e->a].a >= M->h->nnode)
            return 0;
        return M->fn[M->ent[e->a].a] == NULL || M->fn[M->ent[e->a].a]->jit_clos == 0;
    case IE_SHOF: up = M->seen[e->b] == M->stamp && M->late[e->b]; break;
    case IE_CELL: case IE_CELLV: case IE_PROP: case IE_GETTER: case IE_SETTER: case IE_ELEM: case IE_PROTO: case IE_HOME: case IE_POOL: case IE_SH0: case IE_SHADD: case IE_CFN: case IE_YSITE: case IE_HOST:
        break;
    default: return 0;
    }
    return up || (e->a != 0 && e->a < no && M->seen[e->a] == M->stamp && M->late[e->a]);
}

/* What stands in for one that is late: 0 when there is nothing. */
static uint64_t im_nobody(JSJitImage *M, uint32_t e, int raw)
{
    JSContext *ctx = M->ctx;

    M->anylate = 1;
    if (im_is_shape(M, e)) {
        if (M->noshape == NULL)
            M->noshape = js_new_shape_nohash(ctx, NULL, JS_PROP_INITIAL_HASH_SIZE, JS_PROP_INITIAL_SIZE, JS_CLASS_OBJECT);
        return (uint64_t)(uintptr_t)M->noshape;
    }
    switch (M->ent[e].op) {
    case IE_FN: case IE_CELL: case IE_CFN: case IE_HOST: return (uint64_t)(uintptr_t)im_nowhere;
    case IE_YSITE: return M->ent[e].x ? (uint64_t)(uintptr_t)im_nowhere : 0;
    }
    if (M->nobody == NULL) {
        /* a function, for most of those that are late are: what does not change of a constant is read ahead of the check that finds out
           that it is not met (its home object, and the prototype of that), so there have to be fields, with nothing in them */
        JSValue v = JS_NewObjectProtoClass(ctx, JS_NULL, JS_CLASS_BYTECODE_FUNCTION);

        if (JS_IsException(v)) {
            JS_FreeValue(ctx, JS_GetException(ctx));
            return 0;
        }
        M->nobody = JS_VALUE_GET_OBJ(v);
        memset(&M->nobody->u.func, 0, sizeof(M->nobody->u.func));
    }
    return raw ? (uint64_t)(uintptr_t)M->nobody : im_hold(M, JIT_OBJVAL(M->nobody), JS_TAG_OBJECT);
}

static int im_late(JSJitImage *M, uint32_t e) { return e != 0 && e < M->h->nent && M->seen[e] == M->stamp && M->late[e]; }

/* What the entity is here and now. */
static uint64_t im_get(JSJitImage *M, uint32_t e)
{
    uint64_t v;

    if (e == 0 || e >= M->h->nent)
        return IM_NONE;
    if (M->seen[e] == M->stamp)
        return M->val[e];
    M->seen[e] = M->stamp;
    M->late[e] = 0;
    M->val[e] = IM_NONE;            /* while it is looked for: one that leads to itself is not there */
    v = im_find_ent(M, e);
    M->late[e] = v == IM_NONE && im_is_late(M, e);
    if (v == IM_NONE && !M->late[e] && !M->bad) {
        M->bad = 1;
        M->why[IF_COUNT + (M->ent[e].op & 31)]++;
        if (M->ctx->rt->jit->stats > 2) {
            char name[2][64];
            JSAtom a = M->ent[e].op == IE_PROP || M->ent[e].op == IE_GETTER || M->ent[e].op == IE_SETTER || M->ent[e].op == IE_SHADD ? im_atom(M, M->ent[e].b) : JS_ATOM_NULL;

            JIT_SAY("jit: %s: entity %u, kind %u (%u, %u) %s is not there\n", JS_AtomGetStrRT(M->ctx->rt, name[0], 64, M->job->co->b->func_name), e,
                    M->ent[e].op, M->ent[e].a, M->ent[e].b, JS_AtomGetStrRT(M->ctx->rt, name[1], 64, a));
        }
    }
    return M->val[e] = v;
}

static JSShape *im_get_shape(JSJitImage *M, uint32_t e)
{
    uint64_t v = im_get(M, e);

    return v != IM_NONE && im_is_shape(M, e) ? (JSShape *)(uintptr_t)v : NULL;
}

static JSFunctionBytecode *im_get_bc(JSJitImage *M, uint32_t e)
{
    uint64_t v = im_get(M, e);

    return v != IM_NONE && (M->ent[e].op == IE_FN || M->ent[e].op == IE_SELFFN) ? (JSFunctionBytecode *)(uintptr_t)v : NULL;
}

/* ---- facts ---- */

/* A function that was not called yet gets its instructions now. */

static int im_holds(JSJitImage *M, const uint32_t *f)
{
    JSContext *ctx = M->ctx;
    JSRuntime *rt = ctx->rt;
    JSJitJob *job = M->job;
    JSFunctionBytecode *b;
    JSShapeProperty *prs;
    JSPlace pr;
    JSObject *p, *q;
    JSShape *sh;
    uint64_t v;
    JSAtom a;

    if (f[0] != IF_GWRITE && im_get(M, f[1]) == IM_NONE)
        return M->anylate |= im_late(M, f[1]);      /* what holds for a thing that is not there does no harm: no way leads to code that needs it */
    switch (f[0]) {
    case IF_CODE: {
        JSImSig s;
        const JSImSig *t;
        uint32_t no;

        if ((b = im_get_bc(M, f[1])) == NULL || M->ent[f[1]].op != IE_FN)
            return 0;
        no = M->ent[f[1]].a;
        if (M->node[no].sig == 0 || M->node[no].sig > M->h->nsig)
            return 0;
        if (!jit_whole_fn(ctx, b))
            return 0;
        js_fnbc_gc_force_trace(rt, b);
        if (M->ok[no] == 0 && b->regvm_code != NULL) {
            t = &M->sig[M->node[no].sig - 1];
            im_sig(ctx, b, &s);
            M->ok[no] = s.d[0] == t->d[0] && s.d[1] == t->d[1] && s.nargs == t->nargs && s.flags == t->flags ? 1 : 2;
            if (M->ok[no] == 2 && rt->jit->stats > 2) {
                char name[64];

                JIT_SAY("jit: %s is another: code %d, constants %d, flags %x %x, arguments %u %u\n", JS_AtomGetStrRT(rt, name, sizeof(name), b->func_name),
                        s.d[0] == t->d[0], s.d[1] == t->d[1], s.flags, t->flags, s.nargs, t->nargs);
            }
        }
        return M->ok[no] == 1;
    }
    case IF_BCOF:
        p = im_obj(M, f[1]);
        return p != NULL && (b = im_get_bc(M, f[2])) != NULL && jit_bc_of(JIT_OBJVAL(p)) == b;
    case IF_VALUE:
        p = im_obj(M, f[1]);
        a = im_atom(M, f[2]);
        v = im_get(M, f[3]);
        return p != NULL && a != JS_ATOM_NULL && v != IM_NONE && (prs = find_own_property(&pr, p, a)) != NULL && !(prs->flags & JS_PROP_TMASK) &&
               js_same_value_bits(js_place_get(pr), im_bits(v)) && watch_value(ctx, job->co, p, a, im_bits(v));
    case IF_LINK:
        p = im_obj(M, f[1]);
        a = im_atom(M, f[2]);
        q = f[3] != 0 ? im_obj(M, f[3]) : NULL;
        if (rt->jit->stats > 3 && p != NULL)
            JIT_SAY("jit: link: entity %u op %u (%u, %u), class %u, prototype as wanted %d, own property %d\n", f[1], M->ent[f[1]].op, M->ent[f[1]].a, M->ent[f[1]].b, JS_CLASS(p),
                    JS_SHAPE(p)->proto == q, find_own_property(&pr, p, a) != NULL);
        return p != NULL && a != JS_ATOM_NULL && (f[3] == 0 || q != NULL) && JS_SHAPE(p)->proto == q && find_own_property(&pr, p, a) == NULL &&
               watch_link(ctx, job->co, p, a);
    case IF_GETTER: case IF_SETTER:
        p = im_obj(M, f[1]);
        a = im_atom(M, f[2]);
        q = im_obj(M, f[3]);
        return p != NULL && a != JS_ATOM_NULL && q != NULL && (prs = find_own_property(&pr, p, a)) != NULL &&
               (prs->flags & JS_PROP_TMASK) == JS_PROP_GETSET && (f[0] == IF_SETTER ? js_place_wide(pr)->u.getset->setter : js_place_wide(pr)->u.getset->getter) == q &&
               watch_accessor(ctx, job->co, p, a, q, f[0] == IF_SETTER ? 2 : 1);
    case IF_NATIVE:
        p = im_obj(M, f[1]);
        return p != NULL && im_native(ctx, p) == f[2] && im_field(p) == f[3];
    case IF_INST: {
        int32_t s;

        p = im_obj(M, f[1]);
        sh = im_get_shape(M, f[2]);
        if (p == NULL || sh == NULL || (b = jit_bc_of(JIT_OBJVAL(p))) == NULL || f[3] > 0xff)
            return 0;
        b->inst_inline_cap = (uint8_t)f[3];     /* what the engine found out about the instances in the run before */
        s = take_instance(ctx, job, p);
        return s >= 0 && job->in.shapes[s].sh == sh;
    }
    case IF_MAKES:
        return (b = im_get_bc(M, f[1])) != NULL && jit_whole_fn(ctx, b) && (uint32_t)jit_makes(rt->jit, b, ctx) == f[2];
    case IF_DIRECT:
        return (b = im_get_bc(M, f[1])) != NULL && jit_whole_fn(ctx, b) && jit_direct(rt->jit, b, ctx) && b->arg_count + 1u == f[2];
    case IF_TRANS:
        sh = im_get_shape(M, f[1]);
        a = im_atom(M, f[2]);
        return sh != NULL && a != JS_ATOM_NULL && im_get_shape(M, f[3]) != NULL && ic_store_is_plain_add(sh, a) &&
               find_hashed_shape_at(rt, sh, a, JS_PROP_C_W_E, JS_SHAPE_OUTGROWN(im_get_shape(M, f[3]))) == im_get_shape(M, f[3]);
    case IF_ARRSH: return im_get_shape(M, f[1]) == ctx->array_shape;
    case IF_RESH: return im_get_shape(M, f[1]) == ctx->regexp_shape;
    case IF_TALEN: {
        int32_t s = (sh = im_get_shape(M, f[1])) != NULL ? take_ta_length(ctx, job, f[2]) : -1;

        return s >= 0 && job->in.shapes[s].sh == sh;
    }
    case IF_ITSH: return ctx->iter_result_shape != NULL && im_get_shape(M, f[1]) == ctx->iter_result_shape;
    case IF_GWRITE:
        a = im_atom(M, f[1]);
        return a != JS_ATOM_NULL && jit_global_slot(ctx, job, a, 1) != NULL;
    default:
        return 0;
    }
}

/* ---- putting code in place ---- */

/* The job's code is a copy of `code` with the shared routines it calls, and a table of `n` entries behind it that is still to be filled. */
static int im_copy(JSJitJob *job, const uint8_t *code, uint32_t len, uint32_t n)
{
    JJOutput *o = &job->out;
    uint32_t tab, i, k, size = len, nr = 0;
    struct { const uint8_t *code; uint32_t key, len, at; } *r = jj_alloc_raw(&job->in.arena, (o->nshared + 1) * sizeof(*r));
    uint8_t *q;

    if (r == NULL)
        return 0;
    for (i = 0; i < o->nshared; i++) {          /* calls of the same one get its number */
        uint32_t key = o->shared[i].helper;

        if ((uint64_t)o->shared[i].pos + 4 > len || key >> 24 >= JSK_KINDS)
            return 0;
        for (k = 0; k < nr && r[k].key != key; k++)
            ;
        if (k == nr) {
            r[k].key = key;
            r[k].code = jj_shared(&job->in.arena, job->in.lay, key, &r[k].len);
            if (r[k].code == NULL)
                return 0;
            r[k].at = (size + 15) & ~15u;
            size = r[k].at + r[k].len;
            nr++;
        }
        o->shared[i].helper = k;
    }
    tab = (size + 7) & ~7u;
    q = jj_alloc_raw(&job->in.arena, tab + 8 * (size_t)n + 8);
    if (q == NULL)
        return 0;
    memcpy(q, code, len);
    for (k = 0; k < nr; k++)
        memcpy(q + r[k].at, r[k].code, r[k].len);
    for (i = 0; i < o->nshared; i++)
        if (!im_call_shared(q + o->shared[i].pos, o->shared[i].pos, r[o->shared[i].helper].at))
            return 0;
    for (i = 0; i < o->nlrelocs; i++)
        if ((uint64_t)o->lrelocs[i].pos + 4 > len || o->lrelocs[i].helper >= n || !jk_link_near(q, o->lrelocs[i].pos, tab + 8 * o->lrelocs[i].helper))
            return 0;
    o->code = q;
    o->code_len = tab + 8 * n;
    o->table = (uint64_t *)(q + tab);
    return 1;
}

static int im_get_value(JSJitImage *M, JSImIn *r, uint64_t *to)
{
    uint64_t v = im_ru(r), x = v >> 2;
    uint32_t e;

    if (r->bad)
        return 0;
    switch (v & 3) {
    case IV_ENT: case IV_RAW:
        e = (uint32_t)x;
        x = x < M->h->nent ? im_get(M, e) : IM_NONE;
        if (x == IM_NONE && v >> 2 < M->h->nent && im_late(M, e) && (x = im_nobody(M, e, (v & 3) == IV_RAW)) == 0 && M->ent[e].op != IE_YSITE)
            x = IM_NONE;
        *to = (v & 3) == IV_RAW ? x & 0xffffffffffffull : x;
        return x != IM_NONE;
    case IV_HELPER:
        *to = x < JH_COUNT ? (uint64_t)(uintptr_t)M->ctx->rt->jit->helper[x] : 0;
        return x < JH_COUNT;
    default:
        if (x == IM_WIDE) {                     /* eight bytes follow */
            if (r->end - r->p < 8)
                return 0;
            memcpy(to, r->p, 8);
            r->p += 8;
            return 1;
        }
        if (x == IM_WIDE + 1) {                 /* an address with a number above it */
            x = im_ru(r);
            v = im_ru(r);
            e = !r->bad && x < M->h->nent ? (uint32_t)x : 0;
            x = im_get(M, e);
            if (x == IM_NONE && im_late(M, e) && (x = im_nobody(M, e, 1)) == 0)
                x = IM_NONE;
            *to = (x & 0xffffffffffffull) | v << 48;
            return x != IM_NONE;
        }
        *to = x;
        return 1;
    }
}

/* 1: the function has the code. 0: something is not as it was when the code was made, or not there yet. */
static int im_place(JSJitImage *M, JSContext *ctx, JSFunctionBytecode *b, uint32_t no)
{
    const JSImPiece *e = &M->piece[no];
    JSRuntime *rt = ctx->rt;
    JSJit *J = rt->jit;
    JSJitJob *job = M->job;
    JJOutput *o = &job->out;
    JSJitCode *co;
    JJArena arena;
    JSImIn r = { NULL, NULL, 0 };
    const uint8_t *code = M->code + e->code_at;
    uint32_t n, i, k, f[4];
    int ok = 1;

#if QJS_JIT_DEBUG
    if (J->max >= 0 && M->ninst >= (uint32_t)J->max)      /* QJS_JIT_MAX: to find the piece that does something wrong */
        return 0;
#endif
    if ((e->flags & IM_TA_PUT) && J->lay.ta_frozen)
        return 0;
    if (M->whole[no] == 0)
        M->whole[no] = im_hash(im_hash(1, code, e->code_len), M->rec + e->rec_at, e->rec_len) == e->sum ? 1 : 2;
    if (M->whole[no] == 2) {
        M->nbroken++;
        M->used[no] = IM_TIMES;
        return 0;
    }
    if (M->raw_no != no + 1) {
        if (M->craw < e->raw_len) {
            free(M->raw);
            M->raw = malloc(M->craw = e->raw_len + 4096);
        }
        M->raw_no = M->raw != NULL && im_unlz(M->rec + e->rec_at, e->rec_len, M->raw, e->raw_len) ? no + 1 : 0;
        if (M->raw_no == 0) {
            M->craw = M->raw != NULL ? M->craw : 0;
            return 0;
        }
    }
    r.p = M->raw;
    r.end = M->raw + e->raw_len;
    if (job->in.arena.base == NULL && jj_arena_init(&job->in.arena, js_jit_host(rt)) != 0)
        return 0;
    if ((co = js_mallocz_rt(rt, sizeof(*co))) == NULL)
        return 0;
    co->b = b;
    co->pc = e->pc;
    co->framed = (uint8_t)e->framed;
    co->next = b->jit->code;
    b->jit->code = co;
    list_add_tail(&co->link, &J->codes);
    co->job = job;
    job->co = co;
    arena = job->in.arena;
    jj_arena_reset(&arena);
    memset(&job->in, 0, sizeof(job->in));
    memset(o, 0, sizeof(*o));
    job->in.arena = arena;
    job->in.lay = &job->lay;
    job->in.ctx = ctx;
    job->globals = 0;
    job->ns = jit_now();
    im_layout(ctx, job);
    M->ctx = ctx;
    M->bad = M->anylate = 0;
    if (++M->stamp == 0) {
        memset(M->seen, 0, M->h->nent * sizeof(M->seen[0]));
        M->stamp = 1;
    }
    js_fnbc_gc_force_trace(rt, b);          /* its code may refer to anything from now on */
    n = (uint32_t)im_ru(&r);
    for (i = 0; i < n && ok; i++) {
        for (k = 0; k < 4; k++)
            f[k] = (uint32_t)im_ru(&r);
        ok = !r.bad && im_holds(M, f);
        if (!ok) {
            if (!M->bad)
                M->why[f[0] < IF_COUNT ? f[0] : 0]++;
            if (J->stats > 2)
            {
                char name[64], who[64];
                JSAtom at = f[0] == IF_VALUE || f[0] == IF_LINK || f[0] == IF_GETTER || f[0] == IF_SETTER || f[0] == IF_TRANS ? im_atom(M, f[2]) : JS_ATOM_NULL;

                JIT_SAY("jit: %s: fact %u about %u (kind %u), %u (%s), %u does not hold\n", JS_AtomGetStrRT(rt, who, sizeof(who), b->func_name), f[0], f[1],
                        f[1] < M->h->nent ? M->ent[f[1]].op : 0, f[2], at != JS_ATOM_NULL ? JS_AtomGetStrRT(rt, name, sizeof(name), at) : "", f[3]);
            }
        }
    }
    ok = ok && (!(e->flags & IM_ITER) || jit_iter_plain(b->realm));
    if (ok) {
        co->nfns = (uint32_t)im_ru(&r);
        ok = !r.bad && co->nfns <= JJ_MAX_FNS && (co->fns = js_mallocz_rt(rt, (co->nfns + 1) * sizeof(co->fns[0]))) != NULL;
        for (i = 0; i < co->nfns && ok; i++) {
            uint32_t made;

            k = (uint32_t)im_ru(&r);
            made = k & 1;
            k >>= 1;
            /* one that is not there yet is not met either, unless the code makes the function objects itself */
            ok = k == 0 || (co->fns[i] = im_get_bc(M, k)) != NULL || (!made && im_late(M, k));
        }
    }
    if (ok) {
        uint32_t ns = (uint32_t)im_ru(&r), *map;

        /* shapes of objects the code did not make yet when it is left */
        ok = !r.bad && ns <= e->raw_len && (map = jj_alloc_raw(&job->in.arena, 4 * (size_t)ns + 8)) != NULL;
        for (i = 0; i < ns && ok; i++) {
            JSShape *sh = im_get_shape(M, k = (uint32_t)im_ru(&r));

            if (sh == NULL && im_late(M, k))
                sh = (JSShape *)(uintptr_t)im_nobody(M, k, 1);
            ok = sh != NULL;
            map[i] = ok ? (uint32_t)take_shape(ctx, job, sh) : 0;
        }
        ok = ok && im_sides(NULL, &r, &job->in.arena, o);
        for (i = 0; i < o->nvobjs && ok; i++) {
            if (!JV_PLAIN(o->vobjs[i].shape))
                continue;
            ok = o->vobjs[i].shape < ns;
            if (ok)
                o->vobjs[i].shape = map[o->vobjs[i].shape];
        }
    }
    if (ok) {
        o->table = M->exec ? M->tab + e->tab_at / 8 : NULL;
#if QJS_JIT_DEBUG
        if (js_env("QJS_JIT_KEPT_COPY") != NULL)     /* as for the second instance of a function */
            o->table = NULL;
#endif
        if (o->table != NULL && o->table[JJ_LINK_SELF] == 0) {
            o->mapped = code;
            o->code_len = (e->code_len + 7) & ~7u;
        } else {
            ok = im_copy(job, code, e->code_len, e->ntab);
        }
    }
    if (ok) {
        o->table[JJ_LINK_DEAD] = 0;
        for (i = JJ_LINK_DEAD + 1; i < e->ntab && ok; i++)
            ok = im_get_value(M, &r, &o->table[i]);
        o->nconsts = (uint32_t)im_ru(&r);
        ok = ok && !r.bad && o->nconsts <= e->raw_len && (o->consts = jj_alloc_raw(&job->in.arena, 8 * (size_t)o->nconsts + 8)) != NULL;
        for (i = 0; i < o->nconsts && ok; i++)
            ok = im_get_value(M, &r, &o->consts[i]);
    }
    ok = ok && !job->in.arena.oom && !co->dead;
    if (!ok) {
        co->job = NULL;
        job->co = NULL;
        jit_code_drop(rt, co);
        return 0;
    }
    o->frame_size = e->frame_size;
    o->at_exits = e->exits_at;
    o->save_at = e->save_at;
    o->self_pos = JN_NONE;
    o->uses_put_epoch = (e->flags & IM_PUT_EPOCH) != 0;
    o->uses_iter = (e->flags & IM_ITER) != 0;
    o->uses_ta_put = (e->flags & IM_TA_PUT) != 0;
    o->ok = 1;
    job->epoch = rt->ic_put_epoch;
    job->gen = J->gv_gen;
    co->born = J->ntaught;
    co->late = M->anylate && M->used[no] + 2 < IM_TIMES;
    job->ns = jit_now() - job->ns;
#if QJS_JIT_DEBUG
    if (J->log != NULL) {
        co->log_no = 100000 * (M->used[no] + 1u) + no;
        fprintf(J->log, "place %u %u %d ", co->log_no, e->pc, e->framed);
        jit_log_name(J, J->log, b);
        fputc('\n', J->log);
    }
#endif
    M->ninplace += o->mapped != NULL;
    M->ninst++;
    M->used[no]++;
    js_jit_finish(rt, job);
    return 1;
}

/* The function is called, or runs long. 1: it has code from the file now. */
static int im_try(JSContext *ctx, JSFunctionBytecode *b)
{
    JSJit *J = ctx->rt->jit;
    JSJitImage *M = J->image;
    const JSImNode *n;
    uint32_t no, i, got = 0, left = 0, c;
    JSJitFn *jf;

    if (!im_wants(M, b) || b->is_lazy || b->regvm_code == NULL || M->job->co != NULL)
        return 0;
    no = b->jit_no - 1;
    c = ++M->calls[no];
    if (c > 4 && (c & (c - 1)) != 0)
        return 0;
    if ((jf = jit_fn(ctx->rt, b)) == NULL || jf->state == JIT_REFUSED || !jit_eligible(b))
        return 0;
    if (jf->sup == 3)
        jit_ask(ctx->rt, jf);
    n = &M->node[no];
    for (i = 0; i < n->npiece; i++) {
        uint8_t was = jf->state;
        const JSJitCode *co;

        for (co = jf->code; co != NULL && (co->dead || co->pc != M->piece[n->piece + i].pc); co = co->next)
            ;
        if (co != NULL)
            continue;
        jf->state = JIT_READY;
        if (im_place(M, ctx, b, n->piece + i))
            got++;
        else
            jf->state = was, left++;
    }
    M->nmiss += left;
    if (left == 0)
        M->calls[no] = 0;
    return got != 0;
}

/* The function came to a loop at `pc`. When it has code of its own it is looked for again at once: what it needs may be there since the last one. */
static void im_here(JSJitImage *M, const JSFunctionBytecode *b, uint32_t pc)
{
    uint32_t no = b->jit_no - 1, i;

    if (b->jit_no == 0 || M->at[no] >= pc)
        return;
    M->at[no] = pc;
    for (i = 0; i < M->node[no].npiece; i++)
        if (M->piece[M->node[no].piece + i].pc == pc)
            M->calls[no] = 0;
}

/* The function is about to be called. */
static void js_jit_first(JSContext *ctx, JSFunctionBytecode *b)
{
    if (b->is_lazy)
        return;                     /* it has no instructions yet, or not the lasting ones */
    if (!im_try(ctx, b) && !im_wants(ctx->rt->jit->image, b))
        js_jit_set_tab(ctx->rt, b);
}

/* A function that needs a frame, or has no code yet, has begun. */
static __attribute__((noinline)) uint8_t *REGVM_CC regvm_t_image(REGVM_ARGS)
{
    JSFunctionBytecode *b = f->b;
    int got = im_try(ctx, b);

    if (!im_wants(ctx->rt->jit->image, b) && !got)
        js_jit_set_tab(ctx->rt, b);
    f->jk = regvm_k = got ? b->jit_tab : js_jit_plain_tab(b);
    if (f->jk == (const void *)regvm_image_table)
        f->jk = regvm_k = js_jit_plain_tab(b);
    __attribute__((musttail)) return REGVM_GO(ip, fr, f, ctx, regvm_k);
}

/* The code from the file left too often: it is not used again. */
static void im_give_up(JSJit *J, const JSFunctionBytecode *b)
{
    if (J->image != NULL && b->jit_no != 0 && J->image->node[b->jit_no - 1].npiece != 0)
        J->image->used[J->image->node[b->jit_no - 1].piece] = IM_TIMES;
}

/* The objects that stood in for others go. */
static void im_drop_nobody(JSJit *J)
{
    JSJitImage *M = J->image;

    if (M == NULL)
        return;
    if (M->nobody != NULL)
        JS_FreeValueRT(J->rt, JIT_OBJVAL(M->nobody));
    if (M->noshape != NULL)
        js_free_shape(J->rt, M->noshape);
    M->nobody = NULL;
    M->noshape = NULL;
}

/* ---- the file ---- */

/* The tables of a unit are there once: the first runtime uses the code where it is, others copy what they need. */
static JSRuntime *im_unit_owner;

static void im_lessons_out(JSJitImage *M);
static void im_unmap(JSJit *J)
{
    JSJitImage *M = J->image;
    uint32_t i;

    if (M == NULL)
        return;
    if (J->stats && M->h != NULL) {
        JIT_SAY("jit: %u pieces put in place, %u of them where they are mapped, %u attempts failed%s;", M->ninst, M->ninplace, M->nmiss,
                M->nbroken ? ", DAMAGED" : "");
        for (i = 0; i < countof(M->why); i++)
            if (M->why[i] != 0)
                JIT_SAY(i < IF_COUNT ? " fact %u: %u" : " entity %u: %u", i < IF_COUNT ? i : i - IF_COUNT, M->why[i]);
        fputc('\n', stderr);
    }
    im_lessons_out(M);
    if (M->atom != NULL)
        for (i = 0; i < M->h->natom; i++)
            JS_FreeAtomRT(J->rt, M->atom[i]);
    if (M->job != NULL && M->job->in.arena.base != NULL)
        jj_arena_free(&M->job->in.arena);
    if (M->rx_data != NULL)
        for (i = 0; i < M->h->nrx; i++)
            free(M->rx_data[i]);
    free(M->rx_data);
    if (M->unit != NULL) {
        if (M->exec) {
            memset(M->tab, 0, M->h->nrx != 0 ? M->rx[0].tab_at : M->h->ntab);     /* the matchers serve every runtime */
            __atomic_store_n(&im_unit_owner, NULL, __ATOMIC_RELEASE);
        }
    } else {
        if (M->code != NULL)
            munmap(M->code, M->h->ncode + M->h->ntab);
        if (M->file != NULL)
            munmap(M->file, M->nfile);
    }
    free(M->job);
    free(M->atom);
    free(M->fn);
    free(M->ok);
    free(M->was);
    free(M->raw);
    free(M->whole);
    free(M->calls);
    free(M->at);
    free(M->used);
    free(M->val);
    free(M->seen);
    free(M->late);
    free(M);
    J->image = NULL;
}

/* The size of all that is in front of the records. */
static uint64_t im_head_size(const JSImHead *h)
{
    return sizeof(*h) + (uint64_t)h->nrx * sizeof(JSImRx) + (uint64_t)h->nnode * sizeof(JSImNode) + (uint64_t)h->nsig * sizeof(JSImSig) + (uint64_t)h->npiece * sizeof(JSImPiece) +
           (uint64_t)h->nent * sizeof(JSImEnt) + (uint64_t)h->natom * 4 + h->nblob;
}

/* Is this a file of this engine? */
static int im_fits(const JSImHead *h)
{
    return memcmp(h->magic, IM_MAGIC, 8) == 0 && h->build == im_build() && h->ntab <= (uint64_t)1 << 31 && h->ncode <= (uint64_t)1 << 31 &&
           ((h->code_off | h->ncode | h->ntab) & (IM_PAGE - 1)) == 0 && h->nroot <= h->nnode && h->nent != 0 && im_head_size(h) + h->nrec <= h->code_off;
}

/* `M->file` holds everything but the code: find its parts, and see that they are sound. */
static int im_parts(JSJitImage *M)
{
    const JSImHead h = *(const JSImHead *)M->file;
    uint64_t n = im_head_size(&h);
    uint32_t i;

    M->h = (const JSImHead *)M->file;
    if (im_hash(2, M->file + sizeof(h), n - sizeof(h)) != h.sum)
        return 0;
    M->rx = (const JSImRx *)(M->h + 1);
    M->node = (const JSImNode *)(M->rx + h.nrx);
    M->sig = (const JSImSig *)(M->node + h.nnode);
    M->piece = (const JSImPiece *)(M->sig + h.nsig);
    M->ent = (const JSImEnt *)(M->piece + h.npiece);
    M->atom_at = (const uint32_t *)(M->ent + h.nent);
    M->blob = (const uint8_t *)(M->atom_at + h.natom);
    M->rec = M->file + n;
    for (i = 0; i < h.nnode; i++)
        if ((uint64_t)M->node[i].first + M->node[i].n > h.nnode || (uint64_t)M->node[i].piece + M->node[i].npiece > h.npiece ||
            (M->node[i].n != 0 && M->node[i].first <= i))
            return 0;
    for (i = 0; i < h.npiece; i++) {
        const JSImPiece *e = &M->piece[i];

        if ((uint64_t)e->code_at + e->code_len > h.ncode || e->ntab <= JJ_LINK_DEAD || e->tab_at % 8 != 0 || e->tab_at + 8 * (uint64_t)e->ntab > h.ntab ||
            (uint64_t)e->rec_at + e->rec_len > h.nrec || e->node >= h.nnode)
            return 0;
    }
    for (i = 0; i < h.nrx; i++) {
        const JSImRx *e = &M->rx[i];

        if ((uint64_t)e->code_at + e->code_len > h.ncode || e->tab_at % 8 != 0 || e->tab_at + 8 * (uint64_t)e->ntab > h.ntab ||
            (uint64_t)e->rec_at + e->rec_len > h.nrec || e->wide > 1)
            return 0;
    }
    M->atom = calloc(h.natom + 1, sizeof(*M->atom));
    M->fn = calloc(h.nnode + 1, sizeof(*M->fn));
    M->ok = calloc(h.nnode + 1, 1);
    M->was = calloc(h.nnode + 1, 1);
    M->whole = calloc(h.npiece + 1, 1);
    M->calls = calloc(h.nnode + 1, sizeof(*M->calls));
    M->at = calloc(h.nnode + 1, sizeof(*M->at));
    M->used = calloc(h.npiece + 1, 1);
    M->val = malloc(((size_t)h.nent + 1) * sizeof(*M->val));
    M->seen = calloc(h.nent + 1, sizeof(*M->seen));
    M->late = calloc(h.nent + 1, 1);
    M->job = calloc(1, sizeof(*M->job));
    M->rx_data = calloc(h.nrx + 1, sizeof(*M->rx_data));
    if (!M->atom || !M->fn || !M->ok || !M->was || !M->whole || !M->calls || !M->at || !M->used || !M->val || !M->seen || !M->late || !M->job || !M->rx_data)
        return 0;
    return 1;
}

/* Map the file. Its code goes where the tables have room behind it. */
static int im_map(JSJit *J, JSJitImage *M, int fd)
{
    JSImHead h;
    struct stat st;
    void *p;

    if (fstat(fd, &st) != 0 || pread(fd, &h, sizeof(h), 0) != (ssize_t)sizeof(h) || !im_fits(&h) ||
        h.code_off > (uint64_t)st.st_size || h.ncode != (uint64_t)st.st_size - h.code_off)
        return 0;
    p = mmap(NULL, h.code_off, PROT_READ, MAP_PRIVATE, fd, 0);
    if (p == MAP_FAILED)
        return 0;
    M->file = p;
    M->nfile = h.code_off;
    if (memcmp(p, &h, sizeof(h)) != 0 || !im_parts(M))
        return 0;
    if (h.ncode == 0)
        return 1;
    p = mmap(NULL, h.ncode + h.ntab, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED)
        return 0;
    M->code = p;
    M->tab = (uint64_t *)(M->code + h.ncode);
#if !defined(__APPLE__)
    if (mmap(p, h.ncode, PROT_READ | PROT_EXEC, MAP_PRIVATE | MAP_FIXED, fd, (off_t)h.code_off) != MAP_FAILED) {
        M->exec = 1;
        return 1;
    }
#endif
    /* it may not run from a file here, or pages are larger: read it, to be copied */
    return mmap(p, h.ncode + h.ntab, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) != MAP_FAILED &&
           pread(fd, p, h.ncode, (off_t)h.code_off) == (ssize_t)h.ncode;
}

/* The first function of a context is there: the names of the file can be made atoms, and the layout compared. */
static int im_check(JSJit *J, JSContext *ctx)
{
    JSJitImage *M = J->image;
    JJLayout lay;
    uint32_t i;

    M->ready = 2;
    im_layout(ctx, M->job);
    im_plain_layout(&lay, &M->job->lay);
    lay.ta_frozen = M->h->lay.ta_frozen;        /* of the single piece, see IM_TA_PUT */
    if (memcmp(&lay, &M->h->lay, sizeof(lay)) != 0) {
        for (i = 0; i < sizeof(lay) && ((uint8_t *)&lay)[i] == ((const uint8_t *)&M->h->lay)[i]; i++)
            ;
        JIT_SAY("jit: the saved code was made for another engine or processor (%u)\n", i);
        return 0;
    }
    for (i = 0; i < M->h->natom; i++) {
        const uint8_t *s = M->blob + M->atom_at[i];
        uint32_t len;
        JSValue v;

        if ((uint64_t)M->atom_at[i] + 4 > M->h->nblob)
            return 0;
        memcpy(&len, s, 4);
        if ((uint64_t)M->atom_at[i] + 4 + ((uint64_t)(len >> 1) << (len & 1)) > M->h->nblob)
            return 0;
        v = len & 1 ? js_new_string16_len(ctx, (const uint16_t *)(s + 4), (int)(len >> 1)) : js_new_string8_len(ctx, (const char *)s + 4, (int)(len >> 1));
        if (JS_IsException(v))
            return 0;
        M->atom[i] = JS_NewAtomStr(ctx, JS_VALUE_GET_STRING(v));
    }
    M->ready = 1;
    return 1;
}

/* A file or unit that does not fit is as good as none: the compiler does the work, unless the host wants none. */
static int im_ready(JSJit *J, JSContext *ctx)
{
    JSJitImage *M = J->image;

    if (likely(M->ready))
        return M->ready == 1;
    if (im_check(J, ctx))
        return 1;
    if (!QJS_JIT_AHEAD && !J->ahead)
        jit_compile_all(J);
    return 0;
}

static void im_note_lesson(JSJitImage *M, uint64_t fn, uint32_t pc, uint32_t reason);

/* The code from the file was left. A run without a compiler can do nothing about it: it is written down for the next build of the file. */
static void im_lesson(JSJitImage *M, JSFunctionBytecode *b, uint32_t pc, uint32_t reason)
{
    const JSImSig *s;

    if (M->les == NULL || b->jit_no == 0 || M->node[b->jit_no - 1].sig == 0)
        return;
    s = &M->sig[M->node[b->jit_no - 1].sig - 1];
    im_note_lesson(M, s->d[0] ^ s->d[1] * 3, pc, reason);
}

static void im_want(JSContext *ctx, JSFunctionBytecode *b)
{
    JSJitImage *M = ctx->rt->jit->image;
    JSImSig s;

    if (M->les == NULL || b->is_lazy)
        return;
    im_sig(ctx, b, &s);
    im_note_lesson(M, s.d[0] ^ s.d[1] * 3, 0, IM_WANTED);
}

static void im_note_lesson(JSJitImage *M, uint64_t fn, uint32_t pc, uint32_t reason)
{
    uint32_t i, n;

    i = (uint32_t)((fn ^ (uint64_t)(pc * 16 + reason) * 0x9e3779b97f4a7c15u) >> 20) & (IM_LESSONS - 1);
    for (n = 0; n < 64; n++, i = (i + 1) & (IM_LESSONS - 1)) {
        JSImLesson *l = &M->les[i];

        if (l->count != 0 && (l->fn != fn || l->pc != pc || l->reason != reason))
            continue;
        l->fn = fn;
        l->pc = pc;
        l->reason = reason;
        l->count++;
        return;
    }
}

/* Write down what was noted so far. */
static int im_lessons_write(JSJitImage *M, const char *name, const char *how)
{
    FILE *f;
    uint32_t i;

    f = fopen(name, how);
    for (i = 0; i < IM_LESSONS && f != NULL; i++)
        if (M->les[i].count != 0)
            fprintf(f, "%016" PRIx64 " %u %u %u\n", M->les[i].fn, M->les[i].pc, M->les[i].reason, M->les[i].count);
    /* a runtime that took nothing from the file did not run the program, and knows nothing about what is of use to it */
    for (i = 0; i < M->h->npiece && f != NULL && M->ninst != 0; i++)
        if (M->used[i] == 0 && M->calls[M->piece[i].node] == 0 && M->node[M->piece[i].node].sig != 0) {
            const JSImSig *s = &M->sig[M->node[M->piece[i].node].sig - 1];

            fprintf(f, "%016" PRIx64 " %u %u 1000\n", s->d[0] ^ s->d[1] * 3, M->piece[i].pc, IM_UNUSED + M->piece[i].framed);
        }
    return f != NULL && fclose(f) == 0 ? 0 : -1;
}

static void im_lessons_out(JSJitImage *M)
{
    if (M->les != NULL && M->les_out != NULL)
        im_lessons_write(M, M->les_out, "a");
    free(M->les);
    M->les = NULL;
}

/* The same for a unit, whose code and tables are part of the program. */
static int im_link_unit(JSJitImage *M, const JSJITUnit *unit)
{
    JSRuntime *none = NULL;

    M->unit = unit;
    M->file = (uint8_t *)unit->head;
    M->nfile = unit->nhead;
    if (unit->nhead < sizeof(JSImHead) || !im_fits((const JSImHead *)unit->head) || im_head_size((const JSImHead *)unit->head) + ((const JSImHead *)unit->head)->nrec > unit->nhead || !im_parts(M))
        return 0;
    memset(M->whole, 1, M->h->npiece);      /* the linker filled in the places the sums were made without; it vouches for the rest */
    M->code = unit->code;
    M->tab = unit->tables;
    M->exec = __atomic_compare_exchange_n(&im_unit_owner, &none, M->rt, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED);
    return 1;
}

/* The matcher of a pattern for subjects of kind `k`, or NULL. Its table holds nothing of this runtime, so that of a unit is used by all of them at
   once: whoever comes first fills it, with the same as anybody else would. */
static void *im_rx(JSJit *J, uint64_t hash, const uint8_t *bc, uint32_t bc_len, int k)
{
    JSJitImage *M = J->image;
    const JSImRx *e;
    uint8_t *raw, *data = NULL, *code;
    uint64_t *tab, head;
    uint32_t i, j, n;

    if (M == NULL || M->h == NULL || bc_len < JJ_RX_HEAD || (!M->exec && M->unit == NULL))
        return NULL;
    memcpy(&head, bc, sizeof(head));
    for (i = 0; i < M->h->nrx; i++)
        if (M->rx[i].hash == hash && M->rx[i].wide == (uint32_t)k && M->rx[i].bc_len == bc_len && M->rx[i].head == head)
            break;
    if (i == M->h->nrx)
        return NULL;
    e = &M->rx[i];
    code = M->code + e->code_at;
    if (e->raw_len < 4 * ((uint64_t)e->ntab + e->nlabels) || (raw = malloc(e->raw_len + 1)) == NULL)
        return NULL;
    n = e->raw_len - 4 * (e->ntab + e->nlabels) + 8 * e->nlabels;
    if ((M->unit == NULL && im_hash(im_hash(1, code, e->code_len), M->rec + e->rec_at, e->rec_len) != e->sum) ||
        !im_unlz(M->rec + e->rec_at, e->rec_len, raw, e->raw_len) || (uint64_t)e->prog_at + e->prog_len > n || e->prog_len + JJ_RX_HEAD > bc_len ||
        (data = malloc((size_t)n + 8)) == NULL)
        goto fail;
    memcpy(data + 8 * e->nlabels, raw + 4 * (e->ntab + e->nlabels), n - 8 * e->nlabels);
    if (memcmp(data + e->prog_at, bc + JJ_RX_HEAD, e->prog_len) != 0)
        goto fail;
    for (j = 0; j < e->nlabels; j++) {
        uint64_t at = 0;

        memcpy(&at, raw + 4 * (e->ntab + j), 4);
        if (at >= e->code_len)
            goto fail;
        at += (uintptr_t)code;
        memcpy(data + 8 * j, &at, 8);
    }
    tab = M->tab + e->tab_at / 8;
    for (j = 0; j < e->ntab; j++) {
        uint32_t w;
        uint64_t none = 0;

        memcpy(&w, raw + 4 * j, 4);
        if (w == IM_RX_DATA) {
            if (__atomic_compare_exchange_n(&tab[j], &none, (uint64_t)(uintptr_t)data, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
                if (M->unit == NULL)
                    M->rx_data[i] = data;
                data = NULL;
            }
        } else if (w < JH_COUNT) {
            __atomic_store_n(&tab[j], (uint64_t)(uintptr_t)J->helper[w], __ATOMIC_RELEASE);
        } else {
            goto fail;
        }
    }
    free(data);
    free(raw);
    return code;
fail:
    free(data);
    free(raw);
    return NULL;
}

/* A function got its instructions. */
static void js_jit_image_fn(JSJit *J, JSFunctionBytecode *b)
{
    if (!QJS_JIT_AHEAD && J->save != NULL)
        im_save_fn(J->save, b);
    if (J->image != NULL && b->realm != NULL && im_ready(J, b->realm)) {
        im_load_fn(J->image, b);
        im_look_for(J->image, b, 1);
    }
}

/* For tools: the files the environment names. */
static void js_jit_image_open(JSRuntime *rt)
{
    JSJit *J = rt->jit;
    const char *in = QJS_JIT_AHEAD ? NULL : js_env("QJS_JIT_KEPT"), *out = QJS_JIT_AHEAD ? NULL : js_env("QJS_JIT_KEEP");
    int fd = -1;

    if (out != NULL) {
        J->save = calloc(1, sizeof(*J->save));
        if (J->save != NULL) {
            J->save->out = out;
            J->save->J = J;
            J->count = 1;
            J->sync = 1;                /* what is compiled when, and so what is learned, is the same every time */
        }
        return;
    }
    if (in == NULL && &qjs_jit_unit == NULL)
        return;
    if (in != NULL && (fd = open(in, O_RDONLY | O_CLOEXEC)) < 0)
        return;
    J->image = calloc(1, sizeof(*J->image));
    if (J->image != NULL)
        J->image->rt = rt;
    if (J->image != NULL && !(in != NULL ? im_map(J, J->image, fd) : im_link_unit(J->image, &qjs_jit_unit))) {
        JIT_SAY("jit: %s holds no code for this engine\n", in != NULL ? in : "the unit");
        J->image->h = J->image->file != NULL ? J->image->h : NULL;
        if (J->image->h == NULL)
            J->image->code = NULL;
        free(J->image->atom);
        J->image->atom = NULL;
        im_unmap(J);
    }
    if (J->image != NULL)
        J->image->only = js_env("QJS_JIT_KEPT_ONLY") != NULL || in == NULL;
    if (js_env("QJS_JIT_KEPT_ONLY") != NULL)
        J->ahead = 1;
    if (J->image != NULL && J->image->only && (J->image->les_out = js_env("QJS_JIT_LESSONS")) != NULL)
        J->image->les = calloc(IM_LESSONS, sizeof(JSImLesson));
    if (fd >= 0)
        close(fd);
}
