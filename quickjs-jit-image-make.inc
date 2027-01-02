/*
 * Code compiled ahead of time: making the file.
 */

/* How an address is reached. ent: its entity, once it was needed. */
typedef struct JSImName { uint64_t at; uint32_t parent, key, ent; uint8_t op, tag, cost; } JSImName;
#define IM_COSTS 32
#define IM_ARENA ((size_t)32 << 20)     /* two compiles of one function, and nobody waits for them */
#define IM_NAMES (1u << 20)

typedef struct JSImTree { uint32_t parent, key, no, piece, npiece, sig; JSFunctionBytecode *b; uint8_t kept; } JSImTree;
typedef struct JSImMade {
    JSImPiece h;
    size_t code, rec;               /* in the buffers */
    JReloc *lrel;
    uint32_t nlrel;
    JReloc *shared;                 /* its calls of shared routines, behind lrel */
    uint32_t nshared;
} JSImMade;

typedef struct JSImRxMade {
    JSImRx h;
    size_t code, rec;
    JReloc *lrel;
    uint32_t nlrel;
} JSImRxMade;

/* A routine that is in the file once (jj_shared). */
typedef struct JSImShared {
    uint32_t key, len, code_at, calls;
    size_t code;                    /* in the buffer */
} JSImShared;

/* The part of all instructions that ran which a call has to be to be worth inlining, for each byte of the function's bytecode. */
#define IM_HOT 4e-8
#define IM_COPIES 10
#define IM_OPEN_SHAPES 4
#define IM_SMALL 0.001      /* the instructions that together are this part of all that ran are made small, not fast */
#define IM_FEW 0.02         /* and in this part long sequences are calls of routines the whole file shares */
#define IM_ALONE 0.1        /* a function that is built in where it is called keeps code of its own if this part of its runs is elsewhere, */
#define IM_ALONE_ALL 2e-4   /* and that is this part of all that ran */
#define IM_SOME 0.1         /* in this part allocations and calls of C functions are */

/* The heap's objects the program can reach: a set, and those whose own references were not followed yet. */
typedef struct JSImAlive {
    JSGCObjectHeader **tab, **todo;
    uint32_t size, n, ntodo;
    uint8_t failed;
} JSImAlive;

typedef struct JSImSave {
    JSImAlive alive;
    JSImLesson *unused;             /* code that would not be entered */
    uint32_t nunused, cunused;
    double all;                     /* instructions that ran */
    const char *out;                /* NULL: written when JS_WriteJITCode asks for it */
    char *lessons;                  /* the file of earlier runs, or NULL: the one the environment names */
    uint8_t links;                  /* the places a unit needs are written too */
    JSJit *J;
    JSContext *ctx;
    JSJitJob *job;
    JSImTree *tree;                 /* the program's functions, by the number they have in this run, less one */
    uint32_t ntree, ctree;
    JSImName *name;
    uint32_t nname, cname, *idx, mask;
    uint32_t *queue[IM_COSTS], nq[IM_COSTS], cq[IM_COSTS];
    JSImEnt *ent;
    uint32_t nent, cent, *eidx, emask;
    JSImSig *sig;
    uint32_t nsig, csig;
    JSAtom *atom;
    uint32_t natom, catom;
    uint32_t *fact;                 /* four words each, of the function being made */
    uint32_t nfact, cfact;
    JSImMade *made;
    uint32_t nmade, cmade;
    const JSFunctionBytecode *own;  /* what is being compiled */
    struct JSImRxMade *rx;          /* matchers of regexps */
    uint32_t nrx, crx;
    JSImShared *shared;
    uint32_t nshared, cshared;
    JSJitBuf code, rec;
    uint8_t oom, done;
    uint32_t nfail, nunnamed, ndrop;
} JSImSave;

static int im_grow(JSImSave *K, void *vec, size_t size, uint32_t *cap, uint32_t need)
{
    void **v = vec, *q;
    uint32_t c;

    if (need <= *cap)
        return 1;
    c = need * 2 + 64;
    q = realloc(*v, c * size);
    if (q == NULL) {
        K->oom = 1;
        return 0;
    }
    *v = q;
    *cap = c;
    return 1;
}

/* ---- the functions of the program ---- */

static void im_note(JSImSave *K, JSFunctionBytecode *b, uint32_t parent, uint32_t key)
{
    if (b->jit_no == 0) {
        if (!im_grow(K, &K->tree, sizeof(K->tree[0]), &K->ctree, K->ntree + 1))
            return;
        memset(&K->tree[K->ntree], 0, sizeof(K->tree[0]));
        K->tree[K->ntree].b = b;
        b->jit_no = ++K->ntree;
    } else if (parent == 0) {
        return;
    }
    K->tree[b->jit_no - 1].parent = parent;
    K->tree[b->jit_no - 1].key = key;
}

/* A function has its instructions, and its constants with it. In a program that is compiled at once those inside it came first. */
static void im_save_fn(JSImSave *K, JSFunctionBytecode *b)
{
    int i;

    if (K->done)
        return;
    im_note(K, b, 0, im_root_key(K->J->rt, b));
    for (i = 0; i < b->cpool_count && b->jit_no != 0; i++)
        if (JS_VALUE_GET_TAG(b->cpool[i]) == JS_TAG_FUNCTION_BYTECODE)
            im_note(K, JS_VALUE_GET_PTR(b->cpool[i]), b->jit_no, (uint32_t)i);
}

/* ---- names ---- */

static uint32_t im_find(const JSImSave *K, uint64_t at)
{
    uint32_t i;

    if (K->idx != NULL)
        for (i = (uint32_t)(at * 0x9e3779b97f4a7c15u >> 40) & K->mask; K->idx[i] != 0; i = (i + 1) & K->mask)
            if (K->name[K->idx[i] - 1].at == at)
                return K->idx[i];
    return 0;
}

static void im_push(JSImSave *K, uint32_t cost, uint32_t no)
{
    if (im_grow(K, &K->queue[cost], sizeof(uint32_t), &K->cq[cost], K->nq[cost] + 1))
        K->queue[cost][K->nq[cost]++] = no;
}

/* `at` is reached this way: the name's number, from 1, or 0. A way that is no better than a known one changes nothing. */
static uint32_t im_name(JSImSave *K, const void *p, int op, int tag, uint32_t parent, uint32_t key, uint32_t cost)
{
    uint64_t at = (uint64_t)(uintptr_t)p;
    uint32_t no = im_find(K, at), i;
    JSImName *n;
    int twice = QJS_HEAD8 && op == IE_GSLOT && no != 0 && K->name[no - 1].op != IE_GSLOT;

    if (at == 0 || cost >= IM_COSTS)
        return 0;
    /* The first property of an object is where the object is: the place gets a name of its own, and the object keeps the one that others refer to. Code never
       has the address of the object with the variables of scripts; for any other the address says too little and has no name. */
    if (twice && K->name[no - 1].op == IE_NONE)
        return no;
    if (twice && K->name[no - 1].op != IE_GVOBJ)
        op = IE_NONE;
    if (no == 0 || twice) {
        if (K->nname == IM_NAMES || !im_grow(K, &K->name, sizeof(K->name[0]), &K->cname, K->nname + 1))
            return 0;
        if (K->idx == NULL || 2 * (K->nname + 1) > K->mask) {
            uint32_t cap = K->idx == NULL ? 4096 : 4 * (K->mask + 1), *t = calloc(cap, sizeof(*t));

            if (t == NULL) {
                K->oom = 1;
                return 0;
            }
            for (no = 0; no < K->nname; no++) {
                for (i = (uint32_t)(K->name[no].at * 0x9e3779b97f4a7c15u >> 40) & (cap - 1); t[i] != 0 && K->name[t[i] - 1].at != K->name[no].at; i = (i + 1) & (cap - 1))
                    ;
                t[i] = no + 1;
            }
            free(K->idx);
            K->idx = t;
            K->mask = cap - 1;
        }
        for (i = (uint32_t)(at * 0x9e3779b97f4a7c15u >> 40) & K->mask; K->idx[i] != 0 && K->name[K->idx[i] - 1].at != at; i = (i + 1) & K->mask)
            ;
        K->idx[i] = no = ++K->nname;
        K->name[no - 1].at = at;
    } else if (K->name[no - 1].cost <= cost) {
        return no;
    }
    n = &K->name[no - 1];
    n->parent = parent;
    n->key = key;
    n->ent = 0;
    n->op = (uint8_t)op;
    n->tag = (uint8_t)tag;
    n->cost = (uint8_t)cost;
    return no;
}

/* A value found in the heap: objects are looked through in turn, at the cost it takes to get there. */
static void im_reach(JSImSave *K, JSValue v, int op, uint32_t parent, uint32_t key, uint32_t cost)
{
    int tag = JS_VALUE_GET_TAG(v);
    uint32_t no, was;

    if (tag == JS_TAG_SYMBOL) {
        im_name(K, JS_VALUE_GET_PTR(v), op, tag, parent, key, cost);
        return;
    }
    if (tag != JS_TAG_OBJECT || cost >= IM_COSTS)
        return;
    was = im_find(K, (uint64_t)(uintptr_t)JS_VALUE_GET_PTR(v));
    if (was != 0 && K->name[was - 1].cost <= cost)
        return;
    no = im_name(K, JS_VALUE_GET_PTR(v), op, 0, parent, key, cost);
    if (no != 0)
        im_push(K, cost, no);
}

static int im_plain_name(JSRuntime *rt, JSAtom a)
{
    return a != JS_ATOM_NULL && (__JS_AtomIsTaggedInt(a) || a < JS_ATOM_END || rt->atom_array[a]->atom_type == JS_ATOM_TYPE_STRING);
}

static void im_look(JSImSave *K, JSObject *p, uint32_t no, uint32_t cost)
{
    JSFunctionBytecode *b = jit_bc_of(JIT_OBJVAL(p));
    JSRuntime *rt = K->ctx->rt;
    JSShapeProperty *prs;
    int i;

    if (b != NULL) {
        for (i = 0; p->u.func.var_refs != NULL && i < b->closure_var_count; i++) {
            JSVarRef *vr = p->u.func.var_refs[i];

            if (vr == NULL || !vr->is_detached || vr->pvalue != &vr->value)
                continue;
            im_name(K, &vr->value, IE_CELL, 0, no, (uint32_t)i, cost + 1);
            im_reach(K, vr->value, IE_CELLV, no, (uint32_t)i, cost + 1);
        }
        if (p->u.func.home_object != NULL)
            im_reach(K, JIT_OBJVAL(p->u.func.home_object), IE_HOME, no, 0, cost + 1);
    }
    if (JS_SHAPE(p)->proto != NULL)
        im_reach(K, JIT_OBJVAL(JS_SHAPE(p)->proto), IE_PROTO, no, 0, cost + 1);
    if ((b != NULL || JO_W(p)->is_prototype) && JS_SHAPE(p)->is_hashed) {
        uint32_t s = im_find(K, (uint64_t)(uintptr_t)JS_SHAPE(p));

        if (s != 0)
            K->name[s - 1].tag = 1;         /* others have it too */
        else
            im_name(K, JS_SHAPE(p), IE_SHOF, 0, no, 0, cost + 1);
    }
    for (i = 0, prs = get_shape_prop(JS_SHAPE(p)); i < JS_SHAPE(p)->prop_count; i++, prs++) {
        JSPlace pr = js_place(p, (uint32_t)i);
        int t = prs->flags & JS_PROP_TMASK;

        if (!im_plain_name(rt, prs->atom))
            continue;
        if (t == JS_PROP_GETSET) {
            if (js_place_wide(pr)->u.getset->getter != NULL)
                im_reach(K, JIT_OBJVAL(js_place_wide(pr)->u.getset->getter), IE_GETTER, no, prs->atom, cost + 2);
            if (js_place_wide(pr)->u.getset->setter != NULL)
                im_reach(K, JIT_OBJVAL(js_place_wide(pr)->u.getset->setter), IE_SETTER, no, prs->atom, cost + 2);
        } else if (t == JS_PROP_NORMAL) {
            /* what functions and prototypes have stays where it is; other objects come and go */
            int stays = b != NULL || JO_W(p)->is_prototype || jit_bc_of(js_place_get(pr)) != NULL;

            im_reach(K, js_place_get(pr), IE_PROP, no, prs->atom, cost + (prs->atom == JS_ATOM_prototype ? 1 : stays ? 2 : 4));
        }
    }
    if (JO_W(p)->fast_array && JS_CLASS(p) == JS_CLASS_ARRAY && JS_ARR_GENERIC(p) && p->u.array.count <= 32)
        for (i = 0; i < (int)p->u.array.count; i++)
            im_reach(K, p->u.array.u.values[i], IE_ELEM, no, (uint32_t)i, cost + 6);
}

static void im_alive_add(JSRuntime *rt, JSGCObjectHeader *gp)
{
    JSImAlive *L = &rt->jit->save->alive;
    uint32_t h, i;

    if (L->n * 2 >= L->size) {
        uint32_t size = L->size != 0 ? L->size * 2 : 1u << 16;
        JSGCObjectHeader **tab = calloc(size, sizeof(*tab)), **todo = tab != NULL ? realloc(L->todo, size * sizeof(*todo)) : NULL;

        if (todo == NULL) {
            free(tab);
            L->failed = 1;
            return;
        }
        for (i = 0; i < L->size; i++)
            if (L->tab[i] != NULL) {
                for (h = (uint32_t)((uintptr_t)L->tab[i] >> 4) * 0x9e3779b1u & (size - 1); tab[h] != NULL; h = (h + 1) & (size - 1))
                    ;
                tab[h] = L->tab[i];
            }
        free(L->tab);
        L->tab = tab;
        L->todo = todo;
        L->size = size;
    }
    for (h = (uint32_t)((uintptr_t)gp >> 4) * 0x9e3779b1u & (L->size - 1); L->tab[h] != NULL; h = (h + 1) & (L->size - 1))
        if (L->tab[h] == gp)
            return;
    L->tab[h] = gp;
    L->todo[L->ntodo++] = gp;
    L->n++;
}

static int im_is_alive(const JSImSave *K, const JSGCObjectHeader *gp)
{
    const JSImAlive *L = &K->alive;
    uint32_t h;

    if (L->failed || L->size == 0)
        return 0;
    for (h = (uint32_t)((uintptr_t)gp >> 4) * 0x9e3779b1u & (L->size - 1); L->tab[h] != NULL; h = (h + 1) & (L->size - 1))
        if (L->tab[h] == gp)
            return 1;
    return 0;
}

/* The outermost function around function `i` of the program. */
static uint32_t im_script_of(const JSImSave *K, uint32_t i)
{
    while (K->tree[i].parent != 0)
        i = K->tree[i].parent - 1;
    return i;
}

/* Find what the program itself can still reach. Compiled code, the notes it is made from and the caches of the interpreter hold more, and a cycle
   of dead objects may not have been collected yet; in a run that has not compiled anything all that is gone when code is put in place.
   Where nothing of a script is left, as when a program is loaded again and again, that says nothing: its code was used while it was there. */
static void im_find_alive(JSImSave *K)
{
    JSRuntime *rt = K->J->rt;
    JSImAlive *L = &K->alive;
    int i;

    im_alive_add(rt, GC_HDR(K->ctx));
    while (L->ntodo != 0 && !L->failed) {
        JSGCObjectHeader *gp = L->todo[--L->ntodo];

        if (JS_GC_TYPE(gp) == JS_GC_OBJ_TYPE_FUNCTION_BYTECODE) {
            const JSFunctionBytecode *b = (const JSFunctionBytecode *)gp;

            for (i = 0; i < b->cpool_count && b->cpool; i++)
                JS_MarkValue(rt, b->cpool[i], im_alive_add);
        } else {
            mark_children(rt, gp, im_alive_add);
        }
    }
}

/* Give a name to everything the heap has that is not too far away. */
static void im_scan(JSImSave *K)
{
    JSContext *ctx = K->ctx;
    JSJit *J = K->J;
    uint32_t i, c, q;
    uint8_t *lives = calloc(K->ntree + 1, 1);      /* scripts the program can still reach a function of */

    im_find_alive(K);
    for (i = 0; i < K->ntree && lives != NULL; i++)
        if (K->tree[i].b != NULL && im_is_alive(K, GC_HDR(K->tree[i].b)))
            lives[im_script_of(K, i)] = 1;
    for (i = 1; i < IM_LAY_COUNT; i++)
        im_name(K, (const void *)(uintptr_t)(im_lay(&K->job->lay, i) & 0xffffffffffffull), IE_LAY, 0, 0, i, 0);
    im_reach(K, ctx->global_obj, IE_GOBJ, 0, 0, 0);
    im_reach(K, ctx->global_var_obj, IE_GVOBJ, 0, 0, 0);
    im_reach(K, ctx->function_proto, IE_FPROTO, 0, 0, 0);
    for (i = 1; i < (uint32_t)ctx->rt->class_count; i++)
        im_reach(K, ctx->class_proto[i], IE_CPROTO, 0, i, 0);
    for (i = 0; i < SELF_COUNT; i++) {
        JSFunctionBytecode *b = jit_bc_of(J->selfs[i]);

        if (b == NULL || J->ctx != ctx)
            continue;
        im_name(K, b, IE_SELFFN, 0, 0, i, 0);
        im_name(K, JS_VALUE_GET_PTR(J->selfs[i]), IE_SELF, 0, 0, i, 0);
    }
    for (i = 0; i < K->ntree; i++) {
        JSFunctionBytecode *b = K->tree[i].b;
        uint32_t no;

        if (b == NULL || b->realm != ctx)
            continue;
        no = im_name(K, b, IE_FN, 0, 0, i, 0);
        if (js_jit_only(ctx->rt, b) != NULL && b->jit_clos == 1 && no != 0 &&
            (im_is_alive(K, GC_HDR(b->jit_self)) || (lives != NULL && !lives[im_script_of(K, i)])))
            im_reach(K, JIT_OBJVAL(b->jit_self), IE_ONLY, no, 0, 1);
    }
    free(lives);
    for (c = 0; c < IM_COSTS && !K->oom; c++)
        for (q = 0; q < K->nq[c] && !K->oom; q++) {
            uint32_t no = K->queue[c][q];

            if (K->name[no - 1].cost == c)          /* else a shorter way was found meanwhile */
                im_look(K, (JSObject *)(uintptr_t)K->name[no - 1].at, no, c);
        }
}

/* ---- entities ---- */

static uint32_t im_entity(JSImSave *K, int op, int x, uint32_t size, uint32_t a, uint32_t b)
{
    JSImEnt e = { (uint8_t)op, (uint8_t)x, (uint16_t)size, a, b };
    uint32_t i, k;

    if (K->nent == 0) {
        if (!im_grow(K, &K->ent, sizeof(e), &K->cent, 1))
            return 0;
        memset(&K->ent[K->nent++], 0, sizeof(e));       /* number 0 is none */
    }
    if (K->eidx == NULL || 2 * (K->nent + 1) > K->emask) {
        uint32_t cap = K->eidx == NULL ? 4096 : 4 * (K->emask + 1), *t = calloc(cap, sizeof(*t));

        if (t == NULL) {
            K->oom = 1;
            return 0;
        }
        for (k = 1; k < K->nent; k++) {
            for (i = (uint32_t)im_hash(0, &K->ent[k], sizeof(e)) & (cap - 1); t[i] != 0; i = (i + 1) & (cap - 1))
                ;
            t[i] = k;
        }
        free(K->eidx);
        K->eidx = t;
        K->emask = cap - 1;
    }
    for (i = (uint32_t)im_hash(0, &e, sizeof(e)) & K->emask; K->eidx[i] != 0; i = (i + 1) & K->emask)
        if (memcmp(&K->ent[K->eidx[i]], &e, sizeof(e)) == 0)
            return K->eidx[i];
    if (!im_grow(K, &K->ent, sizeof(e), &K->cent, K->nent + 1))
        return 0;
    K->ent[K->nent] = e;
    return K->eidx[i] = K->nent++;
}

static uint32_t im_ent(JSImSave *K, const void *p);
static uint32_t im_ent_no(JSImSave *K, uint32_t no);

/* An atom as the file names it, or 0. */
static uint32_t im_atomref(JSImSave *K, JSAtom a)
{
    JSRuntime *rt = K->ctx->rt;
    uint32_t i;

    if (a == JS_ATOM_NULL)
        return 0;
    if (__JS_AtomIsTaggedInt(a))
        return __JS_AtomToUInt32(a) < 1u << 30 ? __JS_AtomToUInt32(a) << 2 | IA_INT : 0;
    if (a < JS_ATOM_END)
        return a << 2 | IA_FIXED;
    if (rt->atom_array[a]->atom_type != JS_ATOM_TYPE_STRING) {
        i = im_ent(K, rt->atom_array[a]);
        return i != 0 ? i << 2 | IA_SYM : 0;
    }
    for (i = K->natom; i-- > 0;)
        if (K->atom[i] == a)
            return (i + 1) << 2 | IA_STR;
    if (!im_grow(K, &K->atom, sizeof(K->atom[0]), &K->catom, K->natom + 1))
        return 0;
    K->atom[K->natom++] = a;
    return K->natom << 2 | IA_STR;
}

/* The entity of an address, or 0. */
static uint32_t im_ent(JSImSave *K, const void *p)
{
    return p != NULL ? im_ent_no(K, im_find(K, (uint64_t)(uintptr_t)p)) : 0;
}

/* ... of the name with that number. */
static uint32_t im_ent_no(JSImSave *K, uint32_t no)
{
    uint32_t a = 0, key;
    const JSImName *n;
    const void *p;

    if (no == 0 || K->name[no - 1].op == IE_NONE)
        return 0;
    n = &K->name[no - 1];
    p = (const void *)(uintptr_t)n->at;
    if (n->op == IE_CELL && K->own != NULL && K->own->jit_clos == 1 && js_jit_only(K->ctx->rt, K->own) != NULL && K->own->jit_self->u.func.var_refs != NULL) {
        /* the function's own variables are there whenever it runs; others that share them may only be made by it */
        const JSObject *f = K->own->jit_self;

        for (key = 0; key < (uint32_t)K->own->closure_var_count; key++)
            if (f->u.func.var_refs[key] != NULL && (const void *)&f->u.func.var_refs[key]->value == p)
                return (a = im_ent(K, K->own)) == 0 ? 0 : im_entity(K, IE_CELL, 0, 0, im_entity(K, IE_ONLY, 0, 0, a, 0), key);
    }
    if (n->ent != 0)
        return n->ent;
    key = n->key;
    if (n->parent != 0 && (a = im_ent_no(K, n->parent)) == 0)
        return 0;
    switch (n->op) {
    case IE_LAY: case IE_FN: case IE_SELFFN: case IE_SELF: case IE_CPROTO: a = key; key = 0; break;
    case IE_PROP: case IE_GETTER: case IE_SETTER:
        if ((key = im_atomref(K, key)) == 0)
            return 0;
        break;
    case IE_GSLOT:
        if ((a = im_atomref(K, key)) == 0)
            return 0;
        key = 0;
        break;
    case IE_ATOMV:
        if ((key = im_atomref(K, key)) == 0)
            return 0;
        break;
    }
    a = im_entity(K, n->op, n->tag, 0, a, key);
    K->name[no - 1].ent = a;        /* the list may have moved */
    return a;
}

#define IM_MAX_PROPS 512

/* The entity of a shape: its prototype and its properties, one after the other. */
static uint32_t im_shape(JSImSave *K, const void *shape)
{
    JSShape *sh = (JSShape *)shape;
    const JSShapeProperty *prs = get_shape_prop(sh);
    uint32_t no = im_find(K, (uint64_t)(uintptr_t)sh), e, a = 0, ref, n = (uint32_t)sh->prop_count, i;

    if (no != 0 && K->name[no - 1].op == IE_SH0)
        return K->name[no - 1].ent;
    if (!sh->is_hashed || sh->deleted_prop_count != 0 || n > IM_MAX_PROPS || sh->prop_size > 0xffff || jit_is_global(K->ctx, sh) ||
        sh->class_id >= JS_CLASS_INIT_COUNT || JS_BODY_OF(sh) != js_object_body_size(sh->class_id) ||
        (sh->proto != NULL && (a = im_ent(K, sh->proto)) == 0))
        return 0;
    e = im_entity(K, IE_SH0, 0, n == 0 ? (uint32_t)sh->prop_size : 0, a, sh->class_id | (uint32_t)sh->room << 16 | (JS_NARROW(sh) ? 1u << 31 : 0));
    for (i = 0; i < n && e != 0; i++)
        e = (ref = im_atomref(K, prs[i].atom)) == 0 ? 0 : im_entity(K, IE_SHADD, prs[i].flags | (i + 1 == n && JS_SHAPE_OUTGROWN(sh) ? 0x80 : 0), i + 1 == n ? (uint32_t)sh->prop_size : 0, e, ref);
    if (e != 0 && no != 0 && n != 0) {
        const JSImName *o = &K->name[no - 1];
        int shared = o->tag;

        if ((a = im_ent(K, (const void *)(uintptr_t)K->name[o->parent - 1].at)) != 0)
            e = im_entity(K, IE_SHOF, shared, 0, a, e);
    }
    if (e != 0 && (no = im_name(K, sh, IE_SH0, 0, 0, 0, 0)) != 0) {
        K->name[no - 1].op = IE_SH0;
        K->name[no - 1].ent = e;
    }
    return e;
}

static uint32_t im_shape_no(JSImSave *K, int32_t s) { return s < 0 ? 0 : im_shape(K, K->job->in.shapes[s].sh); }

/* What a value refers to. */
static uint32_t im_value(JSImSave *K, JSValue v)
{
    if (JS_VALUE_GET_TAG(v) == JS_TAG_STRING && JS_VALUE_GET_STRING(v)->atom_type == JS_ATOM_TYPE_STRING) {
        uint32_t ref = im_atomref(K, js_get_atom_index(K->ctx->rt, JS_VALUE_GET_STRING(v)));

        return ref != 0 ? im_entity(K, IE_ATOMV, 0, 0, 0, ref) : 0;
    }
    return im_ent(K, JS_VALUE_GET_PTR(v));
}

/* ---- facts ---- */

/* 0 when something it is about has no name; else it is among those of the function. */
static int im_fact(JSImSave *K, int op, uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t i, *f;

    if (a == 0 || K->oom)
        return 0;
    for (i = 0, f = K->fact; i < K->nfact; i++, f += 4)
        if (f[0] == (uint32_t)op && f[1] == a && f[2] == b && f[3] == c)
            return 1;
    if (!im_grow(K, &K->fact, 4 * sizeof(uint32_t), &K->cfact, K->nfact + 1))
        return 0;
    f = K->fact + 4 * K->nfact++;
    f[0] = (uint32_t)op;
    f[1] = a;
    f[2] = b;
    f[3] = c;
    return 1;
}

static int im_fact3(JSImSave *K, int op, uint32_t a, uint32_t b, uint32_t c) { return b != 0 && c != 0 && im_fact(K, op, a, b, c); }

/* The function is the one it was, to its last instruction. */
static int im_fact_code(JSImSave *K, const JSFunctionBytecode *b)
{
    uint32_t e = im_ent(K, b);

    if (e == 0)
        return 0;
    if (K->ent[e].op == IE_SELFFN)
        return 1;                   /* the engine's own */
    if (K->ent[e].op != IE_FN)
        return 0;
    if (K->tree[K->ent[e].a].sig == 0) {
        if (!im_grow(K, &K->sig, sizeof(K->sig[0]), &K->csig, K->nsig + 1))
            return 0;
        im_sig(K->ctx, (JSFunctionBytecode *)b, &K->sig[K->nsig]);
        K->tree[K->ent[e].a].sig = ++K->nsig;
    }
    return im_fact(K, IF_CODE, e, 0, 0);
}

static int im_fact_bc(JSImSave *K, JSValue fn, const void *bc)
{
    return bc == NULL || im_fact3(K, IF_BCOF, im_value(K, fn), im_ent(K, bc), 1);
}

static JSValue im_bits(uint64_t v)
{
    JSValue r;

    memcpy(&r, &v, sizeof(r));
    return r;
}

/* Everything the code may take for granted when it goes this way. */
static int im_way(JSImSave *K, const JJPicWay *w)
{
    const JJInput *in = &K->job->in;
    uint32_t atom, sh;

    if (w->kind == JP_GLOBAL)
        return im_ent(K, w->holder) != 0;
    if (w->kind == JP_STR || w->kind == JP_NUM || w->kind == JP_OBJ)
        return im_fact3(K, IF_VALUE, im_ent(K, w->holder), im_atomref(K, w->atom), im_value(K, im_bits(w->val))) &&
               im_fact_bc(K, im_bits(w->val), w->valbc);
    sh = im_shape_no(K, w->shape);
    if (sh == 0)
        return 0;
    /* a value that is watched where it stands is asked for by its name: the code looks at no shape but the receiver's, and a prototype may
       have hundreds of methods */
    if (!(w->watched && (w->kind == JP_PROTO || w->kind == JP_PROTO2 || w->kind == JP_GETTER || w->kind == JP_SETTER)) &&
        ((w->hshape >= 0 && im_shape_no(K, w->hshape) == 0) || (w->mshape >= 0 && im_shape_no(K, w->mshape) == 0)))
        return 0;
    switch (w->kind) {
    case JP_OWN: case JP_OWN_W:
        return w->holder == NULL || im_ent(K, w->holder) != 0;
    case JP_ADD_W: {
        const JSShape *to = in->shapes[w->hshape].sh;

        return w->watched || im_fact3(K, IF_TRANS, sh, im_atomref(K, get_shape_prop((JSShape *)to)[to->prop_count - 1].atom), im_shape_no(K, w->hshape));
    }
    case JP_GET_OWN: case JP_SET_OWN:
        return im_ent(K, w->valbc) != 0;
    case JP_PROTO: case JP_PROTO2: case JP_GETTER: case JP_SETTER: case JP_ABSENT: {
        const JSObject *q = w->own ? w->holder : ((const JSShape *)in->shapes[w->shape].sh)->proto;
        int n = 0;

        if (w->kind != JP_ABSENT && im_ent(K, w->holder) == 0)
            return 0;
        if (!w->watched && w->kind != JP_ABSENT)
            return 1;               /* the code compares the shapes, and those say where to go on */
        atom = im_atomref(K, w->atom);
        for (; q != w->holder; q = JS_SHAPE(q)->proto)
            if (q == NULL || ++n > JIT_CHAIN || atom == 0 || (JS_SHAPE(q)->proto != NULL && im_ent(K, JS_SHAPE(q)->proto) == 0) ||
                !im_fact(K, IF_LINK, im_ent(K, q), atom, im_ent(K, JS_SHAPE(q)->proto)))
                return 0;
        return w->kind == JP_ABSENT ||
               (im_fact3(K, w->kind == JP_GETTER ? IF_GETTER : w->kind == JP_SETTER ? IF_SETTER : IF_VALUE, im_ent(K, w->holder), atom, im_value(K, im_bits(w->val))) &&
                im_fact_bc(K, im_bits(w->val), w->valbc) &&
                (w->nat == 0 || im_fact(K, IF_NATIVE, im_ent(K, JS_VALUE_GET_OBJ(im_bits(w->val))), im_native(K->ctx, JS_VALUE_GET_OBJ(im_bits(w->val))), im_field(JS_VALUE_GET_OBJ(im_bits(w->val))))));
    }
    default:
        return 0;
    }
}

/* The same for `super.name`: from the object asked to the one that has the name, and what it has. */
static int im_super(JSImSave *K, const JJPicWay *w)
{
    JSObject *q = w->holder;
    JSPlace pr;
    uint32_t atom, n = 0;

    if (w->kind != JP_OBJ && w->kind != JP_GETTER)
        return 0;
    atom = im_atomref(K, w->atom);
    if (atom == 0 || im_ent(K, q) == 0)
        return 0;
    for (; find_own_property(&pr, q, w->atom) == NULL; q = JS_SHAPE(q)->proto)
        if (JO_W(q)->is_exotic || JS_SHAPE(q)->proto == NULL || ++n > JIT_CHAIN || im_ent(K, JS_SHAPE(q)->proto) == 0 ||
            !im_fact(K, IF_LINK, im_ent(K, q), atom, im_ent(K, JS_SHAPE(q)->proto)))
            return 0;
    return im_fact3(K, w->kind == JP_GETTER ? IF_GETTER : IF_VALUE, im_ent(K, q), atom, im_value(K, im_bits(w->val))) &&
           im_fact_bc(K, im_bits(w->val), w->valbc) &&
           (w->nat == 0 || im_fact(K, IF_NATIVE, im_ent(K, JS_VALUE_GET_OBJ(im_bits(w->val))), im_native(K->ctx, JS_VALUE_GET_OBJ(im_bits(w->val))), im_field(JS_VALUE_GET_OBJ(im_bits(w->val)))));
}

/* ---- the input without what cannot be promised ---- */

static void im_prune_site(JSImSave *K, JJSite *s)
{
    int k, n = 0, lost = 0;

    if (s->nmore != 0) {
        /* all of them go to one getter: the shapes are as good as those with a way of their own */
        for (k = 0; k < s->nmore && (s->used & JU_LIST); k++) {
            JJPicWay w = s->w[0];

            w.shape = s->more[k];
            if (!im_way(K, &w))
                break;
        }
        if (k < s->nmore) {
            s->nmore = 0;
            lost = 1;
        }
    }
    for (k = 0; k < s->n; k++) {
        if (s->w[k].used && im_way(K, &s->w[k]))
            s->w[n++] = s->w[k];
        else if (s->w[k].used || (s->used & JU_LIST)) {
            const JJPicWay *w = &s->w[k];

            lost = 1;
            if (K->J->stats > 2) {
                char name[64];

                JIT_SAY("jit: lost a cache entry: kind %d of %s, name of the shape %u, the holder %u, its shape %u, the value %u, the code %u, watched %d\n", w->kind,
                        w->atom != 0 ? JS_AtomGetStrRT(K->ctx->rt, name, sizeof(name), w->atom) : "?", w->shape >= 0 ? im_shape_no(K, w->shape) : 0, w->holder != NULL ? im_ent(K, w->holder) : 0,
                        w->hshape >= 0 ? im_shape_no(K, w->hshape) : 0, w->watched ? im_value(K, im_bits(w->val)) : 0, w->valbc != NULL ? im_ent(K, w->valbc) : 0, w->watched);
            }
        }
    }
    if (n == 0 && s->n != 0)
        s->mega = 1;
    K->ndrop += lost;
    s->n = (uint8_t)n;
    /* a place that saw this many meets others in another run, and there is no compiler then to learn from it */
    s->open = (uint8_t)(lost || n >= IM_OPEN_SHAPES);
}

static int im_prune_callee(JSImSave *K, JJCallee *t)
{
    JSContext *ctx = K->ctx;
    uint32_t e = im_ent(K, t->obj);

    if (e == 0)
        return 0;
    if (t->kind == JC_NATIVE) {
        const JSObject *p = t->obj;

        if (JS_CLASS(p) != JS_CLASS_C_FUNCTION && im_native(ctx, p) != ~1u)
            return 0;
        if (t->extra != NULL && im_ent(K, t->extra) == 0)
            t->extra = NULL;
        if (t->extra == NULL || t->selfobj == NULL || im_ent(K, t->selfobj) == 0)
            t->selffn = -1;
        return im_fact(K, IF_NATIVE, e, im_native(ctx, p), im_field(p));
    }
    if (t->direct && (t->used & JU_DIRECT) && !im_fact(K, IF_DIRECT, e, t->nargs + 1u, 0))
        return 0;
    if (!(t->used & JU_DIRECT))
        t->direct = 0;
    if (!(t->used & JU_MAKE))
        t->make = t->asks = 0;
    else if (t->make != 0 && !im_fact(K, IF_MAKES, e, t->make | (uint32_t)t->asks << 2, 0))
        return 0;
    if (t->only != NULL && im_ent(K, t->only) == 0)
        t->only = NULL;
    if (!(t->used & (JU_ISHAPE | JU_MAKE)) || t->fobj == NULL || t->ishape < 0 || im_ent(K, t->fobj) == 0 || im_shape_no(K, t->ishape) == 0 ||
        !im_fact_bc(K, JIT_OBJVAL(t->fobj), t->obj) || !im_fact(K, IF_INST, im_ent(K, t->fobj), im_shape_no(K, t->ishape), t->icap)) {
        t->fobj = NULL;
        t->ishape = -1;
    }
    if (t->tpl != NULL) {
        JJTpl *o = (JJTpl *)(uintptr_t)t->tpl;
        uint32_t i;
        int k, ok = (t->used & JU_TPL) && im_fact_code(K, t->obj);
        const JSFunctionBytecode *b = t->obj;

        for (k = 0; k < b->cpool_count && ok; k++)
            if (JS_VALUE_GET_TAG(b->cpool[k]) == JS_TAG_STRING)
                im_name(K, JS_VALUE_GET_PTR(b->cpool[k]), IE_POOL, JS_TAG_STRING, im_find(K, (uint64_t)(uintptr_t)b), (uint32_t)k, 1);
        for (i = 0; i < o->n && ok; i++)
            ok = !JS_VALUE_HAS_REF_COUNT(im_bits(o->vals[i])) || im_value(K, im_bits(o->vals[i])) != 0;
        for (k = 0; k < o->nc && ok; k++)
            if (o->from[k] < 0 || o->to[k] < 0 || im_shape_no(K, o->from[k]) == 0 || im_shape_no(K, o->to[k]) == 0)
                o->from[k] = o->to[k] = -1;
        if (!ok)
            t->tpl = NULL;
    }
    return 1;
}

/* The targets of a call: all of them can be made sure of, or none is told apart. */
static void im_prune_call(JSImSave *K, JJCall *c)
{
    int j;

    for (j = 0; j < c->n && c->n != JC_MANY; j++)
        if (!c->used || !im_prune_callee(K, &c->t[j])) {
            K->ndrop += c->used;
            c->n = JC_MANY;
        }
}

/* Take out of the job's input what the code would rely on and the file cannot say. 0: there is nothing to be made of this function. */
static int im_prune(JSImSave *K)
{
    JJInput *in = &K->job->in;
    uint32_t i, k, n, e;
    int j;

    if ((e = im_shape_no(K, in->array_shape)) == 0 || !im_fact(K, IF_ARRSH, e, 0, 0))
        in->array_shape = -1;
    if (im_shape_no(K, in->object_shape) == 0)
        in->object_shape = -1;
    in->null_shape = -1;
    if ((e = im_shape_no(K, in->regexp_shape)) == 0 || !im_fact(K, IF_RESH, e, 0, 0))
        in->regexp_shape = -1;
    for (k = 0; k < countof(in->ta_shape); k++)
        if ((e = im_shape_no(K, in->ta_shape[k])) == 0 || !im_fact(K, IF_TALEN, e, k, 0))
            in->ta_shape[k] = -1;
    if ((e = im_shape_no(K, in->result_shape)) == 0 || !im_fact(K, IF_ITSH, e, 0, 0))
        in->result_shape = -1;
    if (im_shape_no(K, in->this_shape) == 0)
        in->this_shape = -1;
    if (in->self_obj != NULL && im_ent(K, in->self_obj) == 0)
        in->self_obj = NULL;
    if (in->self_new.ishape >= 0 && (in->self_obj == NULL || !(in->self_new.used & JU_ISHAPE) || im_shape_no(K, in->self_new.ishape) == 0 ||
        !im_fact_bc(K, JIT_OBJVAL(in->self_obj), in->self_new.obj) ||
        !im_fact(K, IF_INST, im_ent(K, in->self_obj), im_shape_no(K, in->self_new.ishape), in->self_new.icap)))
        in->self_new.ishape = -1;
    for (i = 0; i < in->nfns; i++) {
        JJFn *f = &in->fns[i];
        const JSFunctionBytecode *b = f->b;
        uint32_t no = im_find(K, (uint64_t)(uintptr_t)b);

        f->scan = NULL;
        if (i != 0 && f->used == 0)
            f->flags &= ~(uint32_t)(JFN_LIGHT | JFN_FRAME | JFN_DIRECT);
        else if (!im_fact_code(K, b)) {
            if (i == 0)
                return 0;
            f->flags &= ~(uint32_t)(JFN_LIGHT | JFN_FRAME | JFN_DIRECT);
            f->used = 0;
        }
        if (i != 0 && !(f->used & JU_ANY)) {
            /* it is only named, or called */
            f->nsites = f->naccs = f->ncalls = 0;
            continue;
        }
        for (k = 0; k < f->npool && no != 0; k++)
            if (JS_VALUE_GET_TAG(b->cpool[k]) != JS_TAG_FUNCTION_BYTECODE && JS_VALUE_HAS_REF_COUNT(b->cpool[k]))
                im_name(K, JS_VALUE_GET_PTR(b->cpool[k]), IE_POOL, JS_VALUE_GET_TAG(b->cpool[k]), no, k, 1);
        for (k = 0; k < f->naccs; k++)
            if (f->accs[k].s.n == 0)
                im_name(K, (const void *)(uintptr_t)f->accs[k].key, IE_GSLOT, 0, 0, f->accs[k].s.w[0].atom, 0);
        for (k = 0; k < f->nsites && f->sites != NULL; k++) {
            if (f->sites[k].n != 0 && f->sites[k].w[0].kind == JP_GLOBAL)
                im_name(K, f->sites[k].w[0].holder, IE_GSLOT, 0, 0, f->sites[k].w[0].atom, 0);
            im_prune_site(K, &f->sites[k]);
        }
        for (k = 0; k < f->nsupers; k++)
            if (!f->supers[k].w.used || !im_super(K, &f->supers[k].w))
                f->supers[k].w.kind = JP_EMPTY;
        for (k = n = 0; k < f->naccs; k++) {
            JJAcc *a = &f->accs[k];
            int ok = a->used;

            if (a->s.n == 0) {      /* a store to a global */
                ok = ok && (e = im_ent(K, (const void *)(uintptr_t)a->key)) != 0 && K->ent[e].op == IE_GSLOT && im_fact(K, IF_GWRITE, K->ent[e].a, 0, 0);
            } else {
                ok = ok && (a->key == 0 || !JS_VALUE_HAS_REF_COUNT(im_bits(a->key)) || im_value(K, im_bits(a->key)) != 0);
                for (j = 0; j < a->s.n && ok; j++)
                    ok = im_way(K, &a->s.w[j]);
            }
            if (ok) {
                f->accs[n++] = *a;
            } else {
                K->ndrop += a->used;
                if (K->J->stats > 2 && a->used)
                    JIT_SAY("jit: lost a private access at %u of node %u, %d shapes, the key %u\n", a->pc, no, a->s.n,
                            a->key != 0 && JS_VALUE_HAS_REF_COUNT(im_bits(a->key)) ? im_value(K, im_bits(a->key)) : 1);
            }
        }
        f->naccs = n;
        for (k = 0; k < f->ncalls; k++) {
            im_prune_call(K, &f->calls[k]);
            if (f->calls[k].n == 1 && f->calls[k].t[0].given != NULL)
                im_prune_call(K, (JJCall *)(uintptr_t)f->calls[k].t[0].given);
        }
        for (k = 0; k < f->ntmpl; k++)
            if (f->tmused == NULL || !f->tmused[k] || im_shape_no(K, f->tmpl[k]) == 0)
                ((int32_t *)(uintptr_t)f->tmpl)[k] = -1;
        for (k = n = 0; k < f->natomv; k++)
            ((JJAtomV *)(uintptr_t)f->atomv)[n++] = f->atomv[k];
    }
    for (i = n = 0; i < in->nfobjs; i++) {
        JJFobj *o = &in->fobjs[i];

        if (!o->used || im_ent(K, o->obj) == 0 || !im_fact_bc(K, JIT_OBJVAL(o->obj), o->bc))
            continue;
        for (k = 0; k < o->ncells; k++) {
            uint64_t *c = (uint64_t *)(uintptr_t)o->cells + 2 * k;

            if (!(o->cused[k] & 1) || im_ent(K, (const void *)(uintptr_t)c[0]) == 0)
                c[0] = 0;
            if (!(o->cused[k] & 2) || im_value(K, im_bits(c[1])) == 0)
                c[1] = 0;
        }
        in->fobjs[n++] = *o;
    }
    in->nfobjs = n;
    if (in->ntrans != 0) {
        uint32_t s;

        for (s = i = n = 0; s < JJ_TRANS_SHAPES; s++) {
            uint32_t last = in->tfirst[s + 1] > i ? in->tfirst[s + 1] : i;

            in->tfirst[s] = (uint16_t)n;
            for (; i < last; i++) {
                JJTrans t = in->trans[i];

                if (t.used && im_shape_no(K, t.from) != 0 &&
                    (t.to < 0 || im_fact3(K, IF_TRANS, im_shape_no(K, t.from), im_atomref(K, t.atom), im_shape_no(K, t.to))))
                    in->trans[n++] = t;
            }
        }
        in->tfirst[JJ_TRANS_SHAPES] = (uint16_t)n;
        in->ntrans = n;
    }
    return !K->oom;
}

/* ---- one function ---- */

/* The file's word for an entry of the table or a constant: its low bits say what the rest is. */
enum { IV_ENT, IV_RAW, IV_NUM, IV_HELPER };

static int im_put_value(JSImSave *K, uint64_t v, uint32_t kind)
{
    const YNursery *yn = K->ctx->rt->nursery;
    uint32_t e = 0;

    if (kind == JLK_HELPER)
        return im_u(&K->rec, v << 2 | IV_HELPER);
    if (kind == JLK_ATOM) {
        uint32_t ref = im_atomref(K, (JSAtom)v);

        if ((ref & 3) == IA_FIXED || (ref & 3) == IA_INT)
            return im_u(&K->rec, v << 2 | IV_NUM);
        /* the number of an atom: as an entity that is one */
        return ref != 0 && (e = im_entity(K, IE_ATOMV, 1, 0, 0, ref)) != 0 && im_u(&K->rec, (uint64_t)e << 2 | IV_ENT);
    }
    if (kind == JLK_SITE || (kind == JLK_RAW && yn != NULL && v >= (uint64_t)(uintptr_t)yn->site && v < (uint64_t)(uintptr_t)(yn->site + countof(yn->site)))) {
        uint32_t i, y = (uint32_t)((const YSite *)(uintptr_t)v - yn->site);

        for (i = 0; i < K->job->in.nshapes && K->job->in.shapes[i].ysite != y; i++)
            ;
        if (i == K->job->in.nshapes || (e = im_shape(K, K->job->in.shapes[i].sh)) == 0 || (e = im_entity(K, IE_YSITE, kind != JLK_SITE, 0, e, 0)) == 0)
            return 0;
        return im_u(&K->rec, (uint64_t)e << 2 | IV_ENT);
    }
    if (v <= 0xffff && kind != JLK_RAW)
        return im_u(&K->rec, v << 2 | IV_NUM);
    if (kind == JLK_RAW || v >> 48 == JJ_TAG_OBJECT) {
        e = im_ent(K, (const void *)(uintptr_t)(v & 0xffffffffffffull));
        if (e != 0 && v >> 48 != 0)
            return im_u(&K->rec, (IM_WIDE + 1) << 2 | IV_NUM) && im_u(&K->rec, e) && im_u(&K->rec, v >> 48);
        return e != 0 && im_u(&K->rec, (uint64_t)e << 2 | IV_RAW);
    }
    if (v >> 48 < JJ_TAG_COUNTED_END) {
        e = im_value(K, im_bits(v));
        return e != 0 && im_u(&K->rec, (uint64_t)e << 2 | IV_ENT);
    }
    return im_u(&K->rec, IM_WIDE << 2 | IV_NUM) && im_put(&K->rec, &v, 8);
}

static void im_name_targets(JSImSave *K, const JJCall *c)
{
    uint32_t j, no;

    for (j = 0; j < c->n && c->n != JC_MANY; j++)
        if (c->t[j].kind == JC_NATIVE && (no = im_find(K, (uint64_t)(uintptr_t)c->t[j].obj)) != 0) {
            im_name(K, c->t[j].cfn, IE_CFN, 0, no, 0, 1);
#if QJS_EMBED
            if (c->t[j].nfast != 0) {
                const JSObject *p = c->t[j].obj;
                const QJSHostFn *fn = p->u.host_fn.fn;
                uint32_t x;

                for (x = 0; x < 4 * fn->n_fast && x < 4 * JJ_FAST_EACH; x++)
                    if ((x & 3) != 3)
                        im_name(K, im_host(p, x), IE_HOST, (int)x, no, im_host_types(fn, x >> 2), 1);
            }
#endif
        }
}

/* The names of what the code may mention without having been asked about it in im_prune. */
static void im_more_names(JSImSave *K)
{
    const JJInput *in = &K->job->in;
    uint32_t i, k;

    for (i = 0; i < in->nfns; i++)
        for (k = 0; k < in->fns[i].ncalls; k++) {
            im_name_targets(K, &in->fns[i].calls[k]);
            if (in->fns[i].calls[k].n == 1 && in->fns[i].calls[k].t[0].given != NULL)
                im_name_targets(K, in->fns[i].calls[k].t[0].given);
        }
}

#if QJS_JIT_DEBUG
/* Is it in one of the engine's tables that code uses? */
static int im_own_data(const YNursery *yn, const void *p)
{
    return yn == NULL ? 0 : ((const char *)p >= (const char *)yn->cls && (const char *)p < (const char *)(yn->cls + countof(yn->cls))) ||
           ((const char *)p >= (const char *)yn->site && (const char *)p < (const char *)(yn->site + countof(yn->site)));
}
#endif

/* Compile `b` for another process and add it to the file. */
static int im_make(JSImSave *K, JSFunctionBytecode *b, uint32_t pc, int framed, const uint16_t *types)
{
    JSRuntime *rt = K->ctx->rt;
    JSJitJob *job = K->job;
    JJOutput *o = &job->out;
    JSJitCode *co = js_mallocz_rt(rt, sizeof(*co));
    size_t rec = K->rec.n, code, top;
    JSImMade *m;
    uint32_t i, used[JJ_MAX_FNS];
    const char *why = "memory";
    char name[64];
    JSJitBuf z = { 0 };
    int ok = 0;

    K->own = b;
    for (i = 0; i < K->nunused; i++)
        if (K->unused[i].pc == pc && K->unused[i].reason == IM_UNUSED + (uint32_t)framed) {
            JSImSig s;

            im_sig(K->ctx, b, &s);
            if (K->unused[i].fn == (s.d[0] ^ s.d[1] * 3) && (pc != 0 || b->jit->dropped == 0)) {
                if (pc == 0)
                    b->jit->dropped = (uint8_t)(1 + framed);
                js_free_rt(rt, co);
                return 1;
            }
        }

    if (co == NULL)
        return 0;
    co->b = b;
    co->pc = pc;
    co->framed = (uint8_t)framed;
    list_add_tail(&co->link, &K->J->codes);
    job->co = co;
    if (!js_jit_take(job, b, pc, framed, NULL)) {
        why = "snapshot";
        goto done;
    }
    job->in.verify = job->in.dump = job->in.exit_every = 0;
    job->in.osr_types = types;
    top = job->in.arena.top;
    for (i = 0; i < 2; i++) {
        if (!jj_compile(&job->in, o)) {
            why = o->why;
            goto done;
        }
        job->in.arena.top = top;        /* nothing of the first compiles is needed but the marks, and how much of the run the code is */
        job->in.within = job->in.seen;
    }
    K->nfact = 0;
    if (!im_prune(K)) {
        why = "names";
        goto done;
    }
    job->in.link = 1;
#if QJS_JIT_DEBUG
    jit_log_open(K->J, job, co);
    if (job->in.log != NULL)
        fprintf(job->in.log, "saved\n");
    job->in.dump = job->in.log != NULL;
#endif
    ok = jj_compile(&job->in, o);
#if QJS_JIT_DEBUG
    jit_log_close(K->J, job, co, ok ? NULL : o->why);
#endif
    if (!ok) {
        why = o->why;
        goto done;
    }
    im_more_names(K);
    if (o->npatches != 0 || o->nrelocs != 0 || co->dead) {
        why = "changed";
        goto done;
    }
    ok = im_u(&K->rec, K->nfact);
    for (i = 0; i < 4 * K->nfact && ok; i++)
        ok = im_u(&K->rec, K->fact[i]);
    /* the functions its frames may be in; the others keep their number and have no name */
    memset(used, 0, sizeof(used));
    used[0] = 1;
    for (i = 0; i < o->nsnaps; i++)
        used[o->snaps[i].fn] = 1;
    for (i = 0; i < o->nexits; i++)
        used[o->exits[i].blame >> 16] = 1;
    ok = ok && im_u(&K->rec, job->in.nfns);
    for (i = 0; i < job->in.nfns && ok; i++) {
        uint32_t e = used[i] ? im_ent(K, job->in.fns[i].b) : 0;

        if (used[i] && e == 0) {
            why = "a function without a name";
            ok = 0;
            break;
        }
        ok = im_u(&K->rec, e << 1 | (e != 0 && (job->in.fns[i].flags & JFN_MADE) != 0));
    }
    {
        uint32_t at = 0, map[256], k;

        for (i = 0; i < o->nvobjs && ok; i++) {
            if (!JV_PLAIN(o->vobjs[i].shape))
                continue;
            for (k = 0; k < at && map[k] != o->vobjs[i].shape; k++)
                ;
            if (k == at) {
                ok = at < countof(map);
                if (ok)
                    map[at++] = o->vobjs[i].shape;
            }
            o->vobjs[i].shape = k;
        }
        ok = ok && im_u(&K->rec, at);
        for (k = 0; k < at && ok; k++) {
            uint32_t e = im_shape(K, job->in.shapes[map[k]].sh);

            ok = e != 0 && im_u(&K->rec, e);
        }
        if (!ok)
            why = "a shape without a name";
    }
    ok = ok && im_sides(&K->rec, NULL, NULL, o);
    for (i = JJ_LINK_DEAD + 1; i < o->nlinks && ok; i++)
        if (!im_put_value(K, o->links[i].v, o->links[i].kind)) {
            why = "an address without a name";
            ok = 0;
#if QJS_JIT_DEBUG
            if (K->J->verify && o->links[i].kind == JLK_RAW && im_own_data(K->ctx->rt->nursery, (const void *)(uintptr_t)o->links[i].v))
                abort();                /* the engine's own: im_lay does not know it */
#endif
            K->nunnamed++;
            if (K->J->stats > 1)
                JIT_SAY("jit: no name for address %llx kind %u\n", (unsigned long long)o->links[i].v, o->links[i].kind);
        }
    ok = ok && im_u(&K->rec, o->nconsts);
    for (i = 0; i < o->nconsts && ok; i++)
        if (!im_put_value(K, o->consts[i], JLK_VALUE)) {
            why = "a constant without a name";
            ok = 0;
            K->nunnamed++;
            if (K->J->stats > 1)
                JIT_SAY("jit: no name for constant %llx\n", (unsigned long long)o->consts[i]);
        }
    code = K->code.n;
    ok = ok && !K->oom && im_lz(&z, K->rec.p + rec, (uint32_t)(K->rec.n - rec)) && im_grow(K, &K->made, sizeof(K->made[0]), &K->cmade, K->nmade + 1) && im_put(&K->code, o->code, o->code_len);
    if (ok) {
        m = &K->made[K->nmade];
        memset(m, 0, sizeof(*m));
        m->lrel = malloc((o->nlrelocs + o->nshared + 1) * sizeof(JReloc));
        if (m->lrel == NULL) {
            ok = 0;
        } else {
            if (o->nlrelocs != 0)
                memcpy(m->lrel, o->lrelocs, o->nlrelocs * sizeof(JReloc));
            m->nlrel = o->nlrelocs;
            m->shared = m->lrel + o->nlrelocs;
            m->nshared = o->nshared;
            if (o->nshared != 0)
                memcpy(m->shared, o->shared, o->nshared * sizeof(JReloc));
            m->code = code;
            m->rec = rec;
            m->h.node = b->jit_no - 1;
            m->h.pc = pc;
            m->h.framed = (uint32_t)framed;
            m->h.flags = (o->uses_put_epoch ? IM_PUT_EPOCH : 0) | (o->uses_iter ? IM_ITER : 0) | (o->uses_ta_put ? IM_TA_PUT : 0);
            m->h.code_len = o->code_len;
            m->h.frame_size = o->frame_size;
            m->h.exits_at = o->at_exits;
            m->h.save_at = o->save_at;
            m->h.ntab = o->nlinks;
            m->h.raw_len = (uint32_t)(K->rec.n - rec);
            K->rec.n = rec;
            m->h.rec_len = (uint32_t)z.n;
            if (!im_put(&K->rec, z.p, z.n))
                K->oom = 1;
            K->nmade++;
            for (i = 1; i < job->in.nfns; i++)
                if (((const JSFunctionBytecode *)job->in.fns[i].b)->jit != NULL)
                    ((const JSFunctionBytecode *)job->in.fns[i].b)->jit->inside += job->in.fns[i].weight * job->in.fns[i].inside;
        }
    }
done:
    free(z.p);
    if (!ok) {
        K->rec.n = rec;
        K->nfail++;
    }
    if (K->J->stats > 1)
        JIT_SAY("jit: %s %s@%u%s: %s%u bytes of code (%u seldom, %u to leave it by %u ways), of %u bytes of bytecode with %u functions inlined, %u facts, %u bytes beside it\n", ok ? "made" : "not made",
                JS_AtomGetStrRT(rt, name, sizeof(name), b->func_name), pc, framed ? " (framed)" : "", ok ? "" : why != NULL ? why : "?", ok ? o->code_len : 0,
                ok ? o->at_exits - o->at_cold : 0, ok ? o->code_len - o->at_exits : 0, o->nexits, (uint32_t)b->regvm_len, job->in.nfns - 1, K->nfact, ok ? (uint32_t)(K->rec.n - rec) : 0);
    job->co = NULL;
    jit_code_free(rt, co);
    return ok;
}

/* ---- the file ---- */

static size_t im_page(size_t n) { return (n + IM_PAGE - 1) & ~(IM_PAGE - 1); }

static int im_piece_order(const void *a, const void *b)
{
    const JSImMade *x = a, *y = b;

    return x->h.node != y->h.node ? (x->h.node < y->h.node ? -1 : 1) : x->h.pc != y->h.pc ? (x->h.pc < y->h.pc ? -1 : 1) : 0;
}

/* Number the functions that matter and those around them, each function's own behind one another. */
static JSImNode *im_nodes(JSImSave *K, uint32_t *pn, uint32_t *proot)
{
    uint32_t i, j, n = 0, at, *order, *first, *next;
    JSImNode *o;

    for (i = 1; i < K->nent; i++)
        if (K->ent[i].op == IE_FN)
            K->tree[K->ent[i].a].kept = 1;
    for (i = 0; i < K->ntree; i++)
        for (j = i; K->tree[j].kept && K->tree[j].parent != 0 && !K->tree[K->tree[j].parent - 1].kept; j = K->tree[j].parent - 1)
            K->tree[K->tree[j].parent - 1].kept = 1;
    /* Scripts that look the same, as a template makes them, are told apart by their turn: each before one that matters keeps its place. */
    for (i = K->ntree; i-- > 1;)
        for (j = i; K->tree[i].kept && K->tree[i].parent == 0 && j-- > 0;)
            if (K->tree[j].parent == 0 && K->tree[j].key == K->tree[i].key) {
                K->tree[j].kept = 1;
                break;
            }
    order = malloc((K->ntree + 1) * sizeof(*order));
    first = calloc(K->ntree + 1, sizeof(*first));
    next = calloc(K->ntree + 1, sizeof(*next));
    o = calloc(K->ntree + 1, sizeof(*o));
    if (order == NULL || first == NULL || next == NULL || o == NULL) {
        free(o);
        o = NULL;
        goto done;
    }
    /* lists of children, in the order of their keys: they were numbered in that order, unless they came before what is around them */
    for (i = K->ntree; i-- > 0;) {
        uint32_t p = K->tree[i].parent, *l;

        if (!K->tree[i].kept || p == 0)
            continue;
        for (l = &first[p - 1]; *l != 0 && K->tree[*l - 1].key < K->tree[i].key; l = &next[*l - 1])
            ;
        next[i] = *l;
        *l = i + 1;
    }
    for (i = 0; i < K->ntree; i++)
        if (K->tree[i].kept && K->tree[i].parent == 0)
            order[n++] = i;
    *proot = n;
    for (at = 0; at < n; at++) {
        const JSImTree *t = &K->tree[order[at]];

        K->tree[order[at]].no = at;
        o[at].key = t->key;
        o[at].sig = t->sig;
        o[at].first = n;
        for (j = first[order[at]]; j != 0; j = next[j - 1])
            order[n++] = j - 1;
        o[at].n = n - o[at].first;
    }
    *pn = n;
done:
    free(order);
    free(first);
    free(next);
    return o;
}

/* The patterns that were worth a matcher in this run. */
static void im_matchers(JSImSave *K)
{
    JSJit *J = K->J;
    JSJitRx *r;
    uint32_t s, j;
    int k;

    for (s = 0; s < JIT_RX_SLOTS; s++)
        for (r = J->rx_tab[s]; r != NULL; r = r->next)
            for (k = 0; k < 2; k++) {
                JSJitBuf raw = { NULL, 0, 0 };
                JJRxOut o;
                JSImRxMade *m;
                size_t rec = K->rec.n;
                int ok = 1;

                if (r->code[k] == NULL)
                    continue;
                jj_arena_reset(&J->rx_arena);
                if (!jj_rx_compile(&J->rx_arena, r->bc, r->bc_len, k ? 16 : 8, 1, &o) || o.nrelocs != 0 || o.nbases != 0)
                    continue;
                if (K->nrx == K->crx) {
                    uint32_t c = K->crx * 2 + 16;

                    m = realloc(K->rx, c * sizeof(*m));
                    if (m == NULL)
                        return;
                    K->rx = m;
                    K->crx = c;
                }
                m = &K->rx[K->nrx];
                memset(m, 0, sizeof(*m));
                for (j = 0; j < o.nlinks && ok; j++) {
                    uint32_t w = o.links[j].kind == JLK_DATA ? IM_RX_DATA : (uint32_t)o.links[j].v;

                    ok = im_put(&raw, &w, 4);
                }
                ok = ok && im_put(&raw, o.labels, 4 * (size_t)o.nlabels) && im_put(&raw, o.data + 8 * o.nlabels, o.data_len - 8 * o.nlabels);
                m->lrel = malloc((o.nlrelocs + 1) * sizeof(*m->lrel));
                m->code = K->code.n;
                if (J->stats > 3)
                    JIT_SAY("jit: matcher of %u bytes of bytecode: %u bytes\n", r->bc_len, o.len);
                ok = ok && m->lrel != NULL && im_put(&K->code, o.code, o.len) && im_lz(&K->rec, raw.p, (uint32_t)raw.n);
                free(raw.p);
                if (!ok) {
                    free(m->lrel);
                    K->oom = 1;
                    return;
                }
                memcpy(m->lrel, o.lrelocs, o.nlrelocs * sizeof(*m->lrel));
                m->nlrel = o.nlrelocs;
                m->rec = rec;
                memcpy(&m->h.head, r->bc, sizeof(m->h.head));
                m->h.hash = r->hash;
                m->h.bc_len = r->bc_len;
                m->h.wide = (uint32_t)k;
                m->h.code_len = o.len;
                m->h.ntab = o.nlinks;
                m->h.rec_len = (uint32_t)(K->rec.n - rec);
                m->h.raw_len = 4 * (o.nlinks + o.nlabels) + o.data_len - 8 * o.nlabels;
                m->h.nlabels = o.nlabels;
                m->h.prog_at = o.bytecode_at;
                m->h.prog_len = o.bytecode_len;
                K->nrx++;
            }
}

/* For a unit: the places in the code that load from the tables, in order, as offsets in the two; the first pair says which processor, and how long the part before the code is. */
static int im_write_links(JSImSave *K, uint32_t nhead, char *name, size_t size)
{
    uint32_t w[2], i, j;
    FILE *f;
    int ok;

    snprintf(name, size, "%s.links", K->out);
    if ((f = fopen(name, "wb")) == NULL)
        return 0;
#if defined(__x86_64__)
    w[0] = 0x3e;
#else
    w[0] = 0xb7;
#endif
    w[1] = nhead;
    ok = fwrite(w, 8, 1, f) == 1;
    for (i = 0; i < K->nmade; i++)
        for (j = 0; j < K->made[i].nlrel && ok; j++) {
            w[0] = K->made[i].h.code_at + K->made[i].lrel[j].pos;
            w[1] = K->made[i].h.tab_at + 8 * K->made[i].lrel[j].helper;
            ok = fwrite(w, 8, 1, f) == 1;
        }
    for (i = 0; i < K->nrx; i++)
        for (j = 0; j < K->rx[i].nlrel && ok; j++) {
            w[0] = K->rx[i].h.code_at + K->rx[i].lrel[j].pos;
            w[1] = K->rx[i].h.tab_at + 8 * K->rx[i].lrel[j].helper;
            ok = fwrite(w, 8, 1, f) == 1;
        }
    return fclose(f) == 0 && ok;
}

/* Make the shared routines that the code calls; their code follows that of the pieces. */
static int im_shared(JSImSave *K)
{
    uint32_t i, j, k, len;
    size_t top = K->job->in.arena.top;

    for (i = 0; i < K->nmade; i++)
        for (j = 0; j < K->made[i].nshared; j++) {
            uint32_t key = K->made[i].shared[j].helper;
            const uint8_t *code;

            for (k = 0; k < K->nshared && K->shared[k].key != key; k++)
                ;
            if (k < K->nshared) {
                K->shared[k].calls++;
                K->made[i].shared[j].helper = k;
                continue;
            }
            code = jj_shared(&K->job->in.arena, &K->job->lay, key, &len);
            if (code == NULL || !im_grow(K, &K->shared, sizeof(K->shared[0]), &K->cshared, K->nshared + 1))
                return 0;
            K->shared[k].key = key;
            K->shared[k].calls = 1;
            K->shared[k].len = len;
            K->shared[k].code = K->code.n;
            if (!im_put(&K->code, code, len))
                return 0;
            K->nshared++;
            K->job->in.arena.top = top;
            K->made[i].shared[j].helper = k;
        }
    return 1;
}

static int im_write(JSImSave *K)
{
    JSImHead h;
    JSJitBuf w = { NULL, 0, 0 }, blob = { NULL, 0, 0 };
    JSImNode *node;
    JSImPiece *piece = calloc(K->nmade + 1, sizeof(*piece));
    uint32_t *atom_at = calloc(K->natom + 1, sizeof(*atom_at)), i, j, nnode = 0, nroot = 0, len;
    size_t c = 0, t = 0, recs = 0, shared = 0, slen = strlen(K->out) + 32;
    uint8_t *code = NULL;
    char *tmp = malloc(slen);
    int ok, fd;

    node = im_nodes(K, &nnode, &nroot);
    ok = piece != NULL && atom_at != NULL && tmp != NULL && node != NULL && !K->oom && im_shared(K);
    for (i = 0; i < K->natom && ok; i++) {
        const JSString *s = K->ctx->rt->atom_array[K->atom[i]];

        atom_at[i] = (uint32_t)blob.n;
        len = (uint32_t)s->len << 1 | s->is_wide_char;
        ok = im_put(&blob, &len, 4) && im_put(&blob, s->is_wide_char ? (const void *)str16((JSString *)s) : (const void *)str8((JSString *)s),
                                              (size_t)s->len << s->is_wide_char) && im_put(&blob, "\0\0\0", (0u - blob.n) & 3);
    }
    if (ok) {
        for (i = 0; i < K->nmade; i++)
            K->made[i].h.node = K->tree[K->made[i].h.node].no;
        for (i = 1; i < K->nent; i++)
            if (K->ent[i].op == IE_FN)
                K->ent[i].a = K->tree[K->ent[i].a].no;
        if (K->nmade != 0)
            qsort(K->made, K->nmade, sizeof(K->made[0]), im_piece_order);
        for (i = 0; i < K->nmade; i++) {
            JSImMade *m = &K->made[i];

            if (node[m->h.node].npiece++ == 0)
                node[m->h.node].piece = i;
            m->h.code_at = (uint32_t)c;
            m->h.tab_at = (uint32_t)t;
            m->h.rec_at = (uint32_t)recs;
            c = (c + m->h.code_len + 15) & ~(size_t)15;
            t += 8 * (size_t)m->h.ntab;
            recs += m->h.rec_len;
        }
        for (i = 0; i < K->nrx; i++) {
            JSImRx *e = &K->rx[i].h;

            e->code_at = (uint32_t)c;
            e->tab_at = (uint32_t)t;
            e->rec_at = (uint32_t)recs;
            c = (c + e->code_len + 15) & ~(size_t)15;
            t += 8 * (size_t)e->ntab;
            recs += e->rec_len;
        }
        for (i = 0; i < K->nshared; i++) {
            K->shared[i].code_at = (uint32_t)c;
            c = (c + K->shared[i].len + 15) & ~(size_t)15;
        }
        memset(&h, 0, sizeof(h));
        memcpy(h.magic, IM_MAGIC, 8);
        h.build = im_build();
        h.ncode = im_page(c);
        h.ntab = im_page(t);
        ok = h.ncode < (uint64_t)1 << 31 && h.ntab < (uint64_t)1 << 31 && (code = calloc(1, h.ncode + 1)) != NULL;
    }
    for (i = 0; i < K->nshared && ok; i++)
        memcpy(code + K->shared[i].code_at, K->code.p + K->shared[i].code, K->shared[i].len);
    for (i = 0; i < K->nmade && ok; i++) {
        const JSImMade *m = &K->made[i];

        memcpy(code + m->h.code_at, K->code.p + m->code, m->h.code_len);
        for (j = 0; j < m->nlrel && ok; j++)
            ok = jk_link(code + m->h.code_at + m->lrel[j].pos, (int64_t)(m->h.code_at + m->lrel[j].pos), (int64_t)(h.ncode + m->h.tab_at + 8 * (uint64_t)m->lrel[j].helper));
        for (j = 0; j < m->nshared && ok; j++)
            ok = im_call_shared(code + m->h.code_at + m->shared[j].pos, m->h.code_at + m->shared[j].pos, K->shared[m->shared[j].helper].code_at);
        piece[i] = m->h;
        piece[i].sum = im_hash(im_hash(1, code + m->h.code_at, m->h.code_len), K->rec.p + m->rec, m->h.rec_len);
    }
    for (i = 0; i < K->nrx && ok; i++) {
        JSImRxMade *m = &K->rx[i];

        memcpy(code + m->h.code_at, K->code.p + m->code, m->h.code_len);
        for (j = 0; j < m->nlrel && ok; j++)
            ok = jk_link(code + m->h.code_at + m->lrel[j].pos, (int64_t)(m->h.code_at + m->lrel[j].pos), (int64_t)(h.ncode + m->h.tab_at + 8 * (uint64_t)m->lrel[j].helper));
        m->h.sum = im_hash(im_hash(1, code + m->h.code_at, m->h.code_len), K->rec.p + m->rec, m->h.rec_len);
    }
    if (ok) {
        if (K->nent == 0)
            im_entity(K, IE_GOBJ, 0, 0, 0, 0);
        h.nroot = nroot;
        h.nnode = nnode;
        h.nsig = K->nsig;
        h.npiece = K->nmade;
        h.nent = K->nent;
        h.natom = K->natom;
        h.nblob = (uint32_t)blob.n;
        h.nrec = (uint32_t)recs;
        im_plain_layout(&h.lay, &K->job->lay);
        h.nrx = K->nrx;
        ok = im_put(&w, &h, sizeof(h));
        for (i = 0; i < K->nrx && ok; i++)
            ok = im_put(&w, &K->rx[i].h, sizeof(JSImRx));
        ok = ok && im_put(&w, node, nnode * sizeof(*node)) && im_put(&w, K->sig, K->nsig * sizeof(K->sig[0])) &&
             im_put(&w, piece, K->nmade * sizeof(*piece)) && im_put(&w, K->ent, K->nent * sizeof(K->ent[0])) &&
             im_put(&w, atom_at, K->natom * sizeof(*atom_at)) && im_put(&w, blob.p, blob.n);
    }
    if (ok) {
        h.sum = im_hash(2, w.p + sizeof(h), w.n - sizeof(h));
        for (i = 0; i < K->nmade && ok; i++)
            ok = im_put(&w, K->rec.p + K->made[i].rec, K->made[i].h.rec_len);
        for (i = 0; i < K->nrx && ok; i++)
            ok = im_put(&w, K->rec.p + K->rx[i].rec, K->rx[i].h.rec_len);
        h.code_off = im_page(w.n);
    }
    if (ok) {
        memcpy(w.p, &h, sizeof(h));
        /* the old file, which processes may have mapped, stays as it is until the new one takes its name */
        snprintf(tmp, slen, "%s.%ld", K->out, (long)getpid());
        fd = open(tmp, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
        ok = fd >= 0 && pwrite(fd, w.p, w.n, 0) == (ssize_t)w.n && pwrite(fd, code, h.ncode, (off_t)h.code_off) == (ssize_t)h.ncode &&
             ftruncate(fd, (off_t)(h.code_off + h.ncode)) == 0;
        if (fd >= 0)
            ok = close(fd) == 0 && ok && IM_RENAME(tmp, K->out) == 0;
        if (!ok && fd >= 0)
            unlink(tmp);
        if (ok && (K->links || js_env("QJS_JIT_UNIT") != NULL))
            ok = im_write_links(K, (uint32_t)w.n, tmp, slen);
        for (i = 0; i < K->nshared; i++)
            shared += K->shared[i].len;
        if (K->J->stats > 3)
            for (i = 0; i < K->nshared; i++)
                JIT_SAY("jit: routine %08x: %u bytes, %u calls\n", K->shared[i].key, K->shared[i].len, K->shared[i].calls);
        if (K->J->stats)
            JIT_SAY("jit: wrote %u pieces and %u matchers: code %zu (%u routines %zu), tables %zu, records %zu, %u entities %zu, %u nodes %zu, names %zu; %u not made (%u unnamed), %u things dropped\n",
                    K->nmade, K->nrx, c, K->nshared, shared, t, recs, K->nent, K->nent * sizeof(K->ent[0]), nnode, nnode * sizeof(*node) + K->nsig * sizeof(K->sig[0]), blob.n + 4 * K->natom,
                    K->nfail, K->nunnamed, K->ndrop);
    }
    free(tmp);
    free(code);
    free(node);
    free(piece);
    free(atom_at);
    free(blob.p);
    free(w.p);
    return ok;
}

/* A function gets compiled code in this run: it is worth some in the next. */
static void im_made(JSRuntime *rt, JSJitFn *jf, const JSJitJob *job)
{
    const JSJitCode *co = job->co;
    uint32_t i, n;

    if (co->pc == 0) {
        jf->made |= 1;
        return;
    }
    for (i = 0; i < jf->nloop && jf->loop[i] != co->pc; i++)
        ;
    if (i < jf->nloop || i == countof(jf->loop))
        return;
    n = (job->in.fns[0].nregs + job->in.fns[0].nvars) * (uint32_t)sizeof(uint16_t);
    jf->ltypes[i] = job->in.osr_types != NULL ? js_malloc_rt(rt, n + 2) : NULL;
    if (jf->ltypes[i] != NULL)
        memcpy(jf->ltypes[i], job->in.osr_types, n);
    jf->loop[jf->nloop++] = co->pc;
}

/* The run is over, and everything it made is still there. */
/* What runs with earlier files wrote down goes into the feedback of the functions, as if it had happened here. */
static void im_lessons_in(JSImSave *K)
{
    const char *name = K->lessons != NULL ? K->lessons : js_env("QJS_JIT_LESSONS");
    FILE *f = name != NULL ? fopen(name, "r") : NULL;
    struct list_head *el;
    JSImLesson *v = NULL;
    uint32_t n = 0, c = 0, i;
    char line[128];

    while (f != NULL && fgets(line, sizeof(line), f) != NULL) {
        JSImLesson l;

        if (sscanf(line, "%" SCNx64 " %u %u %u", &l.fn, &l.pc, &l.reason, &l.count) != 4 || l.count < (l.reason == JX_COLD ? 2 : l.reason == IM_WANTED ? 1 : 16) || !im_grow(K, &v, sizeof(*v), &c, n + 1))
            continue;
        if (l.reason == IM_WANTED)
            l.count = 1000;
        else if (l.reason >= IM_UNUSED) {
            if (im_grow(K, &K->unused, sizeof(*v), &K->cunused, K->nunused + 1))
                K->unused[K->nunused++] = l;
            continue;
        }
        v[n++] = l;
    }
    if (f != NULL)
        fclose(f);
    if (n != 0)
        list_for_each(el, &K->J->fns) {
            JSJitFn *jf = list_entry(el, JSJitFn, link);
            JSFunctionBytecode *b = jf->b;
            JSImSig s;

            if (!jf->watched || jf->fb == NULL || b->realm != K->ctx || b->regvm_code == NULL || b->is_lazy)
                continue;
            im_sig(K->ctx, b, &s);
            for (i = 0; i < n; i++)
                if (v[i].fn == (s.d[0] ^ s.d[1] * 3) && v[i].pc < (uint32_t)b->regvm_len) {
                    if (v[i].reason == IM_WANTED) {
                        uint32_t k;

                        jf->made = 3;               /* whatever an earlier file's run said about it */
                        for (k = 0; k < K->nunused; k++)
                            if (K->unused[k].fn == v[i].fn)
                                K->unused[k].fn = 0;
                    } else {
                        jit_learn(jf, v[i].pc, v[i].reason);
                        jf->cold_ran |= v[i].reason == JX_COLD && v[i].count >= 16;
                    }
                }
        }
    free(v);
}

/* The step a count belongs to: its power of two and the three bits below the first. */
static int im_step(uint32_t n)
{
    int k = 31 - __builtin_clz(n);

    return k * 8 + (int)((uint64_t)n * 8 >> k & 7);
}

/* The count below which instructions that together ran `part` times ran each. */
static double im_below(const double *few, double part)
{
    double below = 0;
    int i;

    for (i = 0; i < 33 * 8 && (below += few[i]) <= part; i++)
        ;
    return (double)((uint64_t)(8 + i % 8) << i / 8) / 8;
}

/* The counts of the blocks become those of all instructions, and `hot` follows from them: how much of the whole a call must be. */
static void im_counts(JSImSave *K)
{
    struct list_head *el;
    double all = 0, few[33 * 8] = { 0 };     /* by how often one ran, eight steps for each doubling: how much that was */
    const char *s = js_env("QJS_JIT_HOT"), *s1 = js_env("QJS_JIT_SMALL"), *s2 = js_env("QJS_JIT_FEW"), *s3 = js_env("QJS_JIT_SOME");
    int i;

    list_for_each(el, &K->J->fns) {
        JSJitFn *jf = list_entry(el, JSJitFn, link);
        JSFunctionBytecode *b = jf->b;
        uint32_t pc, last = 0;
        JIns ins;

        if (jf->cnt == NULL || b->regvm_code == NULL)
            continue;
        /* what begins behind a branch, or where one goes to, and has no count was never compiled: it hardly ran, or it is taken to run as often as
           what stands before it when a run came to such places */
        for (pc = 0; pc < (uint32_t)b->regvm_len && !jf->cold_ran; pc = ins.next) {
            int32_t tgt, handler;
            int fall;

            if (jj_decode(&K->J->lay, b->regvm_code, (uint32_t)b->regvm_len, pc, &ins) < 0)
                break;
            fall = jj_flow(&ins, &tgt, &handler);
            if (tgt >= 0 && tgt < b->regvm_len && jf->cnt[tgt] == ~0u)
                jf->cnt[tgt] = 0;
            if (handler >= 0 && handler < b->regvm_len && jf->cnt[handler] == ~0u)
                jf->cnt[handler] = 0;
            if ((tgt >= 0 || !fall) && jf->cnt[ins.next] == ~0u)
                jf->cnt[ins.next] = 0;
        }
        for (pc = 0; pc < (uint32_t)b->regvm_len; pc = ins.next) {
            if (jj_decode(&K->J->lay, b->regvm_code, (uint32_t)b->regvm_len, pc, &ins) < 0)
                break;
            if (jf->cnt[pc] == ~0u)
                jf->cnt[pc] = last;
            last = jf->cnt[pc];
            jf->weight += last;
            if (last != 0)
                few[im_step(last)] += last;
        }
        all += jf->weight;
    }
    K->all = all;
    K->J->count = 2;
    K->J->hot = all * (s != NULL ? atof(s) : IM_HOT);
    K->J->copies = (s = js_env("QJS_JIT_COPIES")) != NULL ? atof(s) : IM_COPIES;
    K->J->small = im_below(few, all * (s1 != NULL ? atof(s1) : IM_SMALL));
    K->J->few = im_below(few, all * (s2 != NULL ? atof(s2) : IM_FEW));
    K->J->some = im_below(few, all * (s3 != NULL ? atof(s3) : IM_SOME));
    if (K->J->some < K->J->few)
        K->J->some = K->J->few;
}

/* A program may run in a realm of its own beside that of what started it: the one where most was done. */
static JSContext *im_main_realm(JSJit *J)
{
    struct list_head *el, *el1;
    JSContext *best = NULL;
    double most = -1;

    list_for_each(el, &J->rt->context_list) {
        JSContext *ctx = list_entry(el, JSContext, link);
        double n = 0;

        list_for_each(el1, &J->fns) {
            const JSJitFn *jf = list_entry(el1, JSJitFn, link);
            int32_t i;

            for (i = 0; i < jf->b->regvm_len && jf->cnt != NULL && jf->b->realm == ctx; i++)
                n += jf->cnt[i] != ~0u ? jf->cnt[i] : 0;
        }
        if (n > most) {
            most = n;
            best = ctx;
        }
    }
    return best;
}

static int im_build_file(JSRuntime *rt)
{
    JSJit *J = rt->jit;
    JSImSave *K = J->save;
    struct list_head *el, *el1;
    uint32_t i;

    if (K == NULL || K->out == NULL || K->done || (K->ctx = im_main_realm(J)) == NULL)
        return -1;
    if (J->ctx != K->ctx)
        js_jit_selfs_init(J, K->ctx);
    K->done = 1;
    K->job = calloc(1, sizeof(*K->job));
    if (K->job == NULL || jj_arena_init_cap(&K->job->in.arena, IM_ARENA, js_jit_host(J->rt)) != 0)
        return -1;
    J->mode = JS_JIT_FULL;
    if (js_env("QJS_JIT_INL") != NULL)
        J->inl = atoi(js_env("QJS_JIT_INL"));
    im_layout(K->ctx, K->job);
    im_scan(K);
    im_lessons_in(K);
    im_counts(K);
    list_for_each_safe(el, el1, &J->fns) {
        JSJitFn *jf = list_entry(el, JSJitFn, link);
        JSFunctionBytecode *b = jf->b;
        int ok = 0;

        if ((jf->made == 0 && jf->nloop == 0) || b->jit_no == 0 || b->realm != K->ctx || jf->sup == 4)
            continue;
        /* a script runs once, and what it declares is not there when it starts: it is entered at its loops */
        if (jf->nloop != 0 && K->tree[b->jit_no - 1].parent == 0)
            jf->made = 0;
        if (jf->made != 0 && jit_unframed(b))
            ok = im_make(K, b, 0, 0, NULL);
        if (!ok && jf->made != 0)
            ok = im_make(K, b, 0, 1, NULL);
        /* one that was only entered in the middle of a loop is not called often, and what it uses may not be there when it starts */
        for (i = 0; i < jf->nloop; i++)
            if (!ok || jf->made == 0 || b->func_kind != JS_FUNC_NORMAL)
                ok |= im_make(K, b, jf->loop[i], 1, jf->ltypes[i]);
        if (!ok && jf->made == 0)
            im_make(K, b, 0, 1, NULL);
    }
    /* What an earlier run had no use for, since it was built in wherever it was called: this time that may not be so. */
    list_for_each_safe(el, el1, &J->fns) {
        JSJitFn *jf = list_entry(el, JSJitFn, link);

        if (jf->dropped != 0 && jf->weight - jf->inside > IM_ALONE * jf->weight && jf->weight - jf->inside > IM_ALONE_ALL * K->all) {
            if (J->stats > 1)
                JIT_SAY("jit: made after all, %.0f%% of its runs are not built in:\n", 100 * (1 - jf->inside / jf->weight));
            im_make(K, jf->b, 0, jf->dropped - 1, NULL);
        }
    }
    im_matchers(K);
    if (!im_write(K)) {
        JIT_SAY("jit: cannot write %s\n", K->out);
        return -1;
    }
    return 0;
}

static void im_save_free(JSJit *J)
{
    JSImSave *K = J->save;
    uint32_t i;

    if (K == NULL)
        return;
    for (i = 0; i < K->nmade; i++)
        free(K->made[i].lrel);
    for (i = 0; i < IM_COSTS; i++)
        free(K->queue[i]);
    if (K->job != NULL && K->job->in.arena.base != NULL)
        jj_arena_free(&K->job->in.arena);
    free(K->alive.tab);
    free(K->alive.todo);
    free(K->unused);
    free(K->lessons);
    free(K->job);
    free(K->tree);
    free(K->name);
    free(K->idx);
    free(K->ent);
    free(K->eidx);
    free(K->sig);
    free(K->atom);
    free(K->fact);
    free(K->made);
    free(K->shared);
    while (K->nrx != 0)
        free(K->rx[--K->nrx].lrel);
    free(K->rx);
    free(K->code.p);
    free(K->rec.p);
    free(K);
    J->save = NULL;
}
