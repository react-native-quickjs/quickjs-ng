/*
 * QuickJS: the functions of a source that are not called while it is parsed.
 *
 * Most functions of a program are never called, and most of the others much later. The body of a function is therefore skimmed first: it is read
 * as the parser reads it, but no code is made. What comes out is that it is a valid body, where it ends, and which names it takes from
 * around it; the last is what the functions around it need. js_late_parse makes the program from the text, at the first call.
 *
 * The skim accepts a part of the language and gives up on anything else, also on everything that is or may be an error: then the function is
 * parsed as if it had never been skimmed, and the parser reports what there is to report. So a body that it accepts must be
 * one that the parser accepts, and the names must be all that the parser would find. It may list a name that the function does not take from
 * around it (a variable that a function in a block makes in sloppy code): that costs a reference, and changes nothing.
 *
 * Included by quickjs.c.
 */

typedef struct JSSkimName {
    JSAtom atom;  /* counted: the names of a parse stay */
    uint32_t seen; /* the last pass that saw it */
    int at;       /* and where it is in JSSkim.ref since */
    int lex;      /* the innermost binding of a block, in JSSkim.lex, or -1 */
    int var;      /* the innermost variable or parameter of a function, in JSSkim.var, or -1 */
} JSSkimName;

typedef struct JSSkimDecl {
    int name;
    int prev;      /* the outer one of the same name, or -1 */
    uint32_t last; /* var: the place of its last declaration; a private name: SKIM_GETTER and so on */
    bool sloppy;   /* lex: a function that can be declared again */
} JSSkimDecl;

typedef struct JSSkimScope {
    struct JSSkimScope *prev;
    int lex, ref;  /* what there was when it was opened */
    uint32_t place;
} JSSkimScope;

typedef struct JSSkimLabel {
    struct JSSkimLabel *prev;
    int name;
    bool loop;         /* of a loop */
    bool before_label; /* another label follows it */
} JSSkimLabel;

typedef struct JSSkimFunc {
    struct JSSkimFunc *prev;
    int lex, var, ref; /* what there was when it was opened */
    int body_ref;      /* the names of the body begin here, those of the parameters before */
    bool arrow, simple, new_target_allowed, super_allowed, super_call_allowed, arguments_allowed;
    int loops, switches;
    JSSkimLabel *labels;
    uint32_t place;
} JSSkimFunc;

typedef struct JSSkim {
    JSSkimName *name;
    int *hash;     /* numbers of names, plus one */
    int name_count, name_size;
    uint32_t hash_mask, pass;
    int *ref;      /* the names used, in the order of the text: SKIM_REF of their numbers */
    int ref_count, ref_size;
    JSSkimDecl *lex, *var;
    int lex_count, lex_size, var_count, var_size;
    uint32_t place; /* counts the declarations and scopes */
    int depth;
    const uint8_t *limit; /* the text may go on to here */
    JSSkimScope *scope;
    JSSkimFunc *func;
    const uint8_t *body[32]; /* of the functions that are open: the first is that of the one inside the function that is skimmed */
    int level;
    bool reread; /* the text is read a second time, as a pattern */
    bool cover; /* there was a `{a = 1}` that has to become a pattern */
    int private_uses;
    /* functions inside one that was given up, which hold the place where that happened: the skim would give up there again */
    const uint8_t *refused[32];
    int refused_count;
    /* The functions with a direct eval or a `with` that hold a skimmed one: the names of that cannot be told without its code. The source is
       parsed again then, and nothing in them is skimmed. */
    struct { const uint8_t *start, *end; } whole[16];
    int whole_count;
    bool again;
    /* the functions inside the one that is skimmed, with positions from s->buf_start, and the numbers of their names */
    JSSkimRec *rec;
    int *rec_name;
    int rec_count, rec_size, rec_name_count, rec_name_size;
    /* what an earlier skim found out about the functions of the text that is parsed, which begins at inner_base; or NULL */
    const JSSkimInner *inner;
    const uint8_t *inner_base;
    /* What the last skim that was given up found out about the functions that it had completed: they are parsed next. From s->buf_start. */
    JSSkimInner *old;
    const JSSkimRec *found; /* the function that js_skim_body took from one of the two, and which */
    const JSSkimInner *found_in;
    const uint8_t *found_base;
} JSSkim;

#ifndef JS_SKIM_MAX_TEXT
#define JS_SKIM_MAX_TEXT 1000000
#endif
#define JS_SKIM_MAX_VARS 1500
#define JS_SKIM_MAX_DEPTH 400
#define JS_SKIM_REC_MIN 160 /* a shorter body is as well read again */

/* what a private name is: a pair of accessors can share one */
enum { SKIM_GETTER = 1, SKIM_SETTER = 2, SKIM_MEMBER = 4, SKIM_STATIC = 8 };

/* An entry of JSSkim.ref and JSSkim.rec_name: the number of a name, and whether something assigns to it. */
#define SKIM_REF(n) ((n) << 1)
#define SKIM_REF_NAME(r) ((r) >> 1)
#define SKIM_REF_ASSIGNED 1

/* what an expression can be used as */
enum { SKIM_VALUE, SKIM_NAME, SKIM_PLACE };

/* Every function returns -1 to give up; an exception may be pending then. */
#define SKIM_TRY(x) do { if (unlikely((x) < 0)) return -1; } while (0)
#define SKIM_NEXT() SKIM_TRY(next_token(s) ? -1 : 0)
#define SKIM_EXPECT(c) do { if (unlikely(s->token.val != (c))) return -1; SKIM_NEXT(); } while (0)

static int skim_assign(JSParseState *s, JSSkim *k, int flags);
static int skim_expr(JSParseState *s, JSSkim *k, int flags);
static int skim_statement(JSParseState *s, JSSkim *k, int decl_mask);
static int skim_function(JSParseState *s, JSSkim *k, JSParseFunctionEnum type, JSFunctionKindEnum kind);
static int skim_postfix(JSParseState *s, JSSkim *k, bool call);
static int skim_class(JSParseState *s, JSSkim *k, bool expr);

static int skim_name(JSParseState *s, JSSkim *k, JSAtom atom)
{
    uint32_t i;

    for (i = (atom * 0x9E3779B1u) >> 12;; i++) {
        int n = k->hash[i & k->hash_mask];
        if (n == 0)
            break;
        if (k->name[n - 1].atom == atom)
            return n - 1;
    }
    if (js_resize_array(s->ctx, (void **)&k->name, sizeof(k->name[0]), &k->name_size, k->name_count + 1))
        return -1;
    if (k->name_count * 2 > (int)k->hash_mask) {
        uint32_t size = (k->hash_mask + 1) * 4, j;
        int *h = js_mallocz(s->ctx, size * sizeof(h[0])), n;

        if (!h)
            return -1;
        for (n = 0; n < k->name_count; n++) {
            for (j = (k->name[n].atom * 0x9E3779B1u) >> 12; h[j & (size - 1)]; j++)
                ;
            h[j & (size - 1)] = n + 1;
        }
        js_free(s->ctx, k->hash);
        k->hash = h;
        k->hash_mask = size - 1;
        for (i = (atom * 0x9E3779B1u) >> 12; h[i & (size - 1)]; i++)
            ;
    }
    k->name[k->name_count] = (JSSkimName){ JS_DupAtom(s->ctx, atom), 0, 0, -1, -1 };
    k->hash[i & k->hash_mask] = ++k->name_count;
    return k->name_count - 1;
}

static int skim_ref(JSParseState *s, JSSkim *k, JSAtom atom)
{
    int n = skim_name(s, k, atom);

    if (n < 0 || js_resize_array(s->ctx, (void **)&k->ref, sizeof(k->ref[0]), &k->ref_size, k->ref_count + 1))
        return -1;
    k->ref[k->ref_count++] = SKIM_REF(n);
    return 0;
}

/* The expression that was just read, of that kind, gets a value: if it is a name, that is the last one used. */
static inline void skim_assigned(JSSkim *k, int kind)
{
    if (kind == SKIM_NAME)
        k->ref[k->ref_count - 1] |= SKIM_REF_ASSIGNED;
}

static int skim_add_decl(JSParseState *s, JSSkimDecl **pd, int *pcount, int *psize, int name, int prev, uint32_t last, bool sloppy)
{
    if (*pcount >= JS_SKIM_MAX_VARS || js_resize_array(s->ctx, (void **)pd, sizeof((*pd)[0]), psize, *pcount + 1))
        return -1;
    (*pd)[*pcount] = (JSSkimDecl){ name, prev, last, sloppy };
    return (*pcount)++;
}

/* A variable or a parameter of the function. */
static int skim_declare_var(JSParseState *s, JSSkim *k, JSAtom atom)
{
    int n = skim_name(s, k, atom), v;

    if (n < 0 || k->name[n].lex >= k->func->lex)
        return -1;
    v = k->name[n].var;
    if (v < k->func->var) {
        v = skim_add_decl(s, &k->var, &k->var_count, &k->var_size, n, v, 0, false);
        if (v < 0)
            return -1;
        k->name[n].var = v;
    }
    k->var[v].last = ++k->place;
    return 0;
}

/* A binding of the block. */
static int skim_declare_lex(JSParseState *s, JSSkim *k, JSAtom atom, bool sloppy)
{
    int n = skim_name(s, k, atom), v;

    if (n < 0)
        return -1;
    v = k->name[n].var;
    if (v >= k->func->var && k->var[v].last > k->scope->place)
        return -1;
    v = k->name[n].lex;
    if (v >= k->scope->lex)
        return sloppy && k->lex[v].sloppy ? 0 : -1;
    v = skim_add_decl(s, &k->lex, &k->lex_count, &k->lex_size, n, v, 0, sloppy);
    if (v < 0)
        return -1;
    k->name[n].lex = v;
    return 0;
}

/* Whether the name of the current token, an identifier, can be bound or assigned. */
static bool skim_can_bind(const JSParseState *s)
{
    const JSAtom atom = s->token.u.ident.atom;

    return s->token.val == TOK_IDENT && !s->token.u.ident.is_reserved && atom != JS_ATOM_eval && atom != JS_ATOM_arguments &&
        atom != JS_ATOM_let && atom != JS_ATOM_yield && atom != JS_ATOM_await;
}

#define SKIM_PARAM (-1)
#define SKIM_TARGET 0 /* nothing is declared: the pattern assigns */

/* The current token is a name that is declared: by `tok`, or as a parameter. */
static int skim_declare(JSParseState *s, JSSkim *k, int tok)
{
    if (!skim_can_bind(s))
        return -1;
    if (tok == SKIM_PARAM) {
        int n = skim_name(s, k, s->token.u.ident.atom);

        if (n < 0 || k->name[n].var >= k->func->var) /* twice: allowed in some functions */
            return -1;
        tok = TOK_VAR;
    }
    return tok == TOK_VAR ? skim_declare_var(s, k, s->token.u.ident.atom) : skim_declare_lex(s, k, s->token.u.ident.atom, false);
}

static void skim_open(JSSkim *k, JSSkimScope *sc)
{
    sc->prev = k->scope;
    sc->lex = k->lex_count;
    sc->ref = k->ref_count;
    sc->place = ++k->place;
    k->scope = sc;
}

/* The names that the block binds are not taken from around it. */
static void skim_close(JSSkim *k, JSSkimScope *sc)
{
    int i, n;

    if (k->lex_count > sc->lex) {
        for (i = n = sc->ref; i < k->ref_count; i++) {
            if (k->name[SKIM_REF_NAME(k->ref[i])].lex < sc->lex)
                k->ref[n++] = k->ref[i];
        }
        k->ref_count = n;
        while (k->lex_count > sc->lex) {
            const JSSkimDecl *d = &k->lex[--k->lex_count];
            k->name[d->name].lex = d->prev;
        }
    }
    k->scope = sc->prev;
}

static void skim_open_function(JSSkim *k, JSSkimFunc *f, bool arrow)
{
    memset(f, 0, sizeof(*f));
    f->prev = k->func;
    f->lex = k->lex_count;
    f->var = k->var_count;
    f->ref = f->body_ref = k->ref_count;
    f->arrow = arrow;
    f->simple = true;
    f->place = ++k->place;
    k->func = f;
}

/* Drops the names from `from` on that are variables of the function. */
static void skim_drop_vars(JSSkim *k, const JSSkimFunc *f, int from)
{
    int i, n;

    for (i = n = from; i < k->ref_count; i++) {
        if (k->name[SKIM_REF_NAME(k->ref[i])].var < f->var)
            k->ref[n++] = k->ref[i];
    }
    k->ref_count = n;
}

/* `self`: the name that the function has inside it only, or JS_ATOM_NULL. Returns whether it, or an arrow function in it, uses its home object. */
static bool skim_close_function(JSSkim *k, JSSkimFunc *f, JSAtom self)
{
    int i, n;
    bool home = false;

    skim_drop_vars(k, f, f->body_ref);
    k->pass++;
    for (i = n = f->ref; i < k->ref_count; i++) {
        JSSkimName *e = &k->name[SKIM_REF_NAME(k->ref[i])];

        if (e->seen == k->pass) {
            k->ref[e->at] |= k->ref[i] & SKIM_REF_ASSIGNED;
            continue;
        }
        if (e->atom == self)
            continue;
        if (!f->arrow && (e->atom == JS_ATOM_this || e->atom == JS_ATOM_arguments || e->atom == JS_ATOM_new_target || e->atom == JS_ATOM_home_object ||
                          e->atom == JS_ATOM_this_active_func)) {
            home |= e->atom == JS_ATOM_home_object;
            continue;
        }
        e->seen = k->pass;
        e->at = n;
        k->ref[n++] = k->ref[i];
    }
    k->ref_count = n;
    while (k->var_count > f->var) {
        const JSSkimDecl *d = &k->var[--k->var_count];
        k->name[d->name].var = d->prev;
    }
    k->func = f->prev;
    return home;
}

static int skim_enter(JSParseState *s, JSSkim *k)
{
    return ++k->depth > JS_SKIM_MAX_DEPTH || s->token.ptr > k->limit || js_check_stack_overflow(s->ctx->rt, 0) ? -1 : 0;
}

static int skim_pattern(JSParseState *s, JSSkim *k, int tok);

/* What gets a value in a pattern. */
static int skim_element(JSParseState *s, JSSkim *k, int tok)
{
    if (s->token.val == '{' || s->token.val == '[') {
        int bits, next = tok == SKIM_TARGET ? js_parse_skip_parens_token(s, &bits, false) : '=';

        if (next == '=' || next == ',' || next == '}' || next == ']')
            return skim_pattern(s, k, tok);
    }
    if (tok == SKIM_TARGET) {
        const int kind = skim_postfix(s, k, true);

        skim_assigned(k, kind);
        return kind <= SKIM_VALUE ? -1 : 0;
    }
    SKIM_TRY(skim_declare(s, k, tok));
    SKIM_NEXT();
    return 0;
}

/* `tok`: how the names are declared, or SKIM_TARGET */
static int skim_pattern(JSParseState *s, JSSkim *k, int tok)
{
    SKIM_TRY(skim_enter(s, k));
    if (s->token.val == '{') {
        SKIM_NEXT();
        while (s->token.val != '}') {
            bool named = false;

            if (s->token.val == TOK_ELLIPSIS) {
                SKIM_NEXT();
                if (s->token.val == '{' || s->token.val == '[')
                    return -1;
                SKIM_TRY(skim_element(s, k, tok));
                if (s->token.val != '}')
                    return -1;
                break;
            }
            if (s->token.val == TOK_IDENT && peek_token(s, false) != ':') {
                if (tok != SKIM_TARGET)
                    SKIM_TRY(skim_declare(s, k, tok));
                else if (!skim_can_bind(s) || skim_ref(s, k, s->token.u.ident.atom))
                    return -1;
                else
                    skim_assigned(k, SKIM_NAME);
                SKIM_NEXT();
                named = true;
            } else if (s->token.val == '[') {
                SKIM_NEXT();
                SKIM_TRY(skim_expr(s, k, PF_IN_ACCEPTED));
                SKIM_EXPECT(']');
            } else if (token_is_ident(s->token.val) || s->token.val == TOK_STRING || s->token.val == TOK_NUMBER) {
                SKIM_NEXT();
            } else {
                return -1;
            }
            if (!named) {
                SKIM_EXPECT(':');
                SKIM_TRY(skim_element(s, k, tok));
            }
            if (s->token.val == '=') {
                SKIM_NEXT();
                SKIM_TRY(skim_assign(s, k, PF_IN_ACCEPTED));
            }
            if (s->token.val != ',')
                break;
            SKIM_NEXT();
        }
        SKIM_EXPECT('}');
    } else {
        SKIM_EXPECT('[');
        while (s->token.val != ']') {
            bool rest = false;

            if (s->token.val == ',') {
                SKIM_NEXT();
                continue;
            }
            if (s->token.val == TOK_ELLIPSIS) {
                SKIM_NEXT();
                rest = true;
            }
            SKIM_TRY(skim_element(s, k, tok));
            if (rest) {
                if (s->token.val != ']')
                    return -1;
                break;
            }
            if (s->token.val == '=') {
                SKIM_NEXT();
                SKIM_TRY(skim_assign(s, k, PF_IN_ACCEPTED));
            }
            if (s->token.val != ',')
                break;
            SKIM_NEXT();
        }
        SKIM_EXPECT(']');
    }
    k->depth--;
    return 0;
}

static int skim_template(JSParseState *s, JSSkim *k, bool tagged)
{
    while (s->token.val == TOK_TEMPLATE) {
        const uint8_t *p = s->token.ptr + 1;

        if (!tagged && memchr(p, '\\', s->buf_ptr - p)) {
            JSToken cooked = s->token;

            if (js_parse_string(s, '`', true, p, &cooked, &p))
                return -1;
            JS_FreeValue(s->ctx, cooked.u.str.str);
        }
        if (s->token.u.str.sep == '`') {
            SKIM_NEXT();
            return 0;
        }
        SKIM_NEXT();
        SKIM_TRY(skim_expr(s, k, PF_IN_ACCEPTED));
        if (s->token.val != '}')
            return -1;
        free_token(s, &s->token);
        s->got_lf = false;
        s->last_line_num = s->token.line_num;
        s->last_col_num = s->token.col_num;
        if (js_parse_template_part(s, s->buf_ptr))
            return -1;
    }
    return -1;
}

/* Whether the string is `name`, or may be: if it has another form. */
static bool skim_string_is(const JSParseState *s, const char *name)
{
    const JSString *p;

    if (JS_VALUE_GET_TAG(s->token.u.str.str) != JS_TAG_STRING)
        return true;
    p = JS_VALUE_GET_STRING(s->token.u.str.str);
    return p->len == strlen(name) && (p->is_wide_char || !memcmp(str8(p), name, p->len));
}

static int skim_object(JSParseState *s, JSSkim *k)
{
    bool has_proto = false;

    SKIM_NEXT();
    while (s->token.val != '}') {
        JSParseFunctionEnum type = JS_PARSE_FUNC_METHOD;
        JSFunctionKindEnum kind = JS_FUNC_NORMAL;
        bool method = false, shorthand = false;
        JSAtom atom = JS_ATOM_NULL;

        if (s->token.val == TOK_ELLIPSIS) {
            SKIM_NEXT();
            SKIM_TRY(skim_assign(s, k, PF_IN_ACCEPTED));
            goto next;
        }
        if (s->token.val == TOK_IDENT && (token_is_pseudo_keyword(s, JS_ATOM_get) || token_is_pseudo_keyword(s, JS_ATOM_set) ||
                                          token_is_pseudo_keyword(s, JS_ATOM_async))) {
            int c = peek_token(s, false);

            if (c != ':' && c != ',' && c != '}' && c != '(') {
                if (s->token.u.ident.atom == JS_ATOM_async) {
                    if (peek_token(s, true) == '\n')
                        return -1;
                    kind = JS_FUNC_ASYNC;
                } else {
                    type = s->token.u.ident.atom == JS_ATOM_get ? JS_PARSE_FUNC_GETTER : JS_PARSE_FUNC_SETTER;
                }
                method = true;
                SKIM_NEXT();
            }
        }
        if (s->token.val == '*') {
            if (type != JS_PARSE_FUNC_METHOD)
                return -1;
            kind |= JS_FUNC_GENERATOR;
            method = true;
            SKIM_NEXT();
        }
        if (token_is_ident(s->token.val)) {
            shorthand = !method && s->token.val == TOK_IDENT && !s->token.u.ident.is_reserved;
            atom = s->token.u.ident.atom;
            if (shorthand && peek_token(s, false) != ':') {
                /* it is counted before its token goes */
                int c = peek_token(s, false);
                if (c == ',' || c == '}' || c == '=') {
                    if ((atom == JS_ATOM_arguments && (c == '=' || !k->func->arguments_allowed)) || atom == JS_ATOM_let || atom == JS_ATOM_eval || atom == JS_ATOM_await || atom == JS_ATOM_yield)
                        return -1;
                    SKIM_TRY(skim_ref(s, k, atom));
                    SKIM_NEXT();
                    if (s->token.val == '=') { /* only a pattern can have it */
                        SKIM_NEXT();
                        SKIM_TRY(skim_assign(s, k, PF_IN_ACCEPTED));
                        k->cover = true;
                    } else if (c == '=') {
                        return -1;
                    }
                    goto next;
                }
            }
            SKIM_NEXT();
        } else if (s->token.val == TOK_STRING) {
            if (skim_string_is(s, "__proto__"))
                return -1;
            SKIM_NEXT();
        } else if (s->token.val == TOK_NUMBER) {
            SKIM_NEXT();
        } else if (s->token.val == '[') {
            SKIM_NEXT();
            SKIM_TRY(skim_expr(s, k, PF_IN_ACCEPTED));
            SKIM_EXPECT(']');
        } else {
            return -1;
        }
        if (s->token.val == '(') {
            SKIM_TRY(skim_function(s, k, type, kind));
        } else {
            if (method)
                return -1;
            if (atom == JS_ATOM___proto__) {
                if (has_proto)
                    return -1;
                has_proto = true;
            }
            SKIM_EXPECT(':');
            SKIM_TRY(skim_assign(s, k, PF_IN_ACCEPTED));
        }
    next:
        if (s->token.val != ',')
            break;
        SKIM_NEXT();
    }
    SKIM_EXPECT('}');
    return 0;
}

/* The end of an element of an array literal that is a plain value, a decimal number, a string without escapes, null, true, false, !0 or !1, if a
   ',' or a ']' follows it; else NULL or anything that neither follows. */
static const uint8_t *skim_plain_value(const uint8_t *p, const uint8_t *end)
{
    if (*p == '"' || *p == '\'') {
        const uint8_t *q = js_scan_plain(p + 1, end, *p);
        return q < end && *q == *p ? q + 1 : NULL;
    }
    if (*p == '-')
        p++;
    else if (*p == '!')
        return p[1] == '0' || p[1] == '1' ? p + 2 : NULL;
    else if (*p == 'n' && end - p > 4 && !memcmp(p, "null", 4))
        return p + 4;
    else if (*p == 't' && end - p > 4 && !memcmp(p, "true", 4))
        return p + 4;
    else if (*p == 'f' && end - p > 5 && !memcmp(p, "false", 5))
        return p + 5;
    if (is_digit(*p)) {
        if (*p == '0' && is_digit(p[1])) /* 010 */
            return NULL;
        while (is_digit(*p))
            p++;
        if (*p == '.')
            p++;
    } else if (*p == '.' && is_digit(p[1])) {
        p++;
    } else {
        return NULL;
    }
    while (is_digit(*p))
        p++;
    if (*p == 'e' || *p == 'E') {
        p += p[1] == '-' || p[1] == '+' ? 2 : 1;
        if (!is_digit(*p))
            return NULL;
        while (is_digit(*p))
            p++;
    }
    return p;
}

/* Goes over the plain values that follow the token, the '[' of an array literal or a ',' in it, to the ',' or the ']' after the last of them. With
   none the token stays. */
static int skim_plain_elements(JSParseState *s)
{
    const uint8_t *p = s->buf_ptr, *q, *last = NULL;
    int line_num = s->line_num;
    const uint8_t *line_start = s->line_start, *eol = s->eol, *mark = s->mark;

    for (;;) {
        q = skim_plain_value(js_skip_plain_space(s, p), s->buf_end);
        if (!q)
            break;
        q = js_skip_plain_space(s, q);
        if (*q != ',' && *q != ']')
            break;
        last = q;
        line_num = s->line_num;
        line_start = s->line_start;
        eol = s->eol;
        mark = s->mark;
        if (*q == ']')
            break;
        p = q + 1;
    }
    s->line_num = line_num;
    s->line_start = line_start;
    s->eol = eol;
    s->mark = mark;
    if (!last)
        return 0;
    s->buf_ptr = last;
    return next_token(s) ? -1 : 0;
}

static int skim_arguments(JSParseState *s, JSSkim *k)
{
    int n = 0;

    SKIM_NEXT();
    while (s->token.val != ')') {
        if (++n > 60000)
            return -1;
        if (s->token.val == TOK_ELLIPSIS)
            SKIM_NEXT();
        SKIM_TRY(skim_assign(s, k, PF_IN_ACCEPTED));
        if (s->token.val != ',')
            break;
        SKIM_NEXT();
    }
    SKIM_EXPECT(')');
    return 0;
}

static int skim_postfix(JSParseState *s, JSSkim *k, bool call)
{
    int kind = SKIM_VALUE;
    bool chain = false, super = false;

    switch (s->token.val) {
    case TOK_NUMBER: case TOK_STRING: case TOK_NULL: case TOK_TRUE: case TOK_FALSE:
        SKIM_NEXT();
        break;
    case TOK_TEMPLATE:
        SKIM_TRY(skim_template(s, k, false));
        break;
    case TOK_DIV_ASSIGN:
        s->buf_ptr--;
        /* fall thru */
    case '/': {
        JSValue re;

        s->buf_ptr--;
        if (!s->ctx->compile_regexp || js_parse_regexp(s))
            return -1;
        re = s->ctx->compile_regexp(s->ctx, s->token.u.regexp.body, s->token.u.regexp.flags);
        if (JS_IsException(re))
            return -1;
        JS_FreeValue(s->ctx, re);
        SKIM_NEXT();
        break;
    }
    case '(':
        SKIM_NEXT();
        kind = skim_expr(s, k, PF_IN_ACCEPTED);
        SKIM_TRY(kind);
        SKIM_EXPECT(')');
        break;
    case TOK_FUNCTION:
        SKIM_TRY(skim_function(s, k, JS_PARSE_FUNC_EXPR, JS_FUNC_NORMAL));
        break;
    case TOK_THIS:
        if (k->func->arrow)
            SKIM_TRY(skim_ref(s, k, JS_ATOM_this));
        SKIM_NEXT();
        break;
    case TOK_SUPER:
        s->home_uses++;
        SKIM_NEXT();
        if (s->token.val == '(') {
            if (!call || !k->func->super_call_allowed)
                return -1;
            if (k->func->arrow) {
                SKIM_TRY(skim_ref(s, k, JS_ATOM_this_active_func));
                SKIM_TRY(skim_ref(s, k, JS_ATOM_new_target));
                SKIM_TRY(skim_ref(s, k, JS_ATOM_this));
            }
            SKIM_TRY(skim_ref(s, k, JS_ATOM_class_fields_init));
            break;
        }
        if (!k->func->super_allowed || (s->token.val != '.' && s->token.val != '['))
            return -1;
        super = true;
        if (k->func->arrow)
            SKIM_TRY(skim_ref(s, k, JS_ATOM_this));
        SKIM_TRY(skim_ref(s, k, JS_ATOM_home_object));      /* the function around the arrow functions takes it: skim_close_function */
        break;
    case TOK_CLASS:
        SKIM_TRY(skim_class(s, k, true));
        break;
    case TOK_IMPORT:
        SKIM_NEXT();
        if (s->token.val == '.') {
            SKIM_NEXT();
            if (!s->is_module || !token_is_pseudo_keyword(s, JS_ATOM_meta))
                return -1;
            SKIM_NEXT();
            break;
        }
        if (!call)
            return -1;
        SKIM_EXPECT('(');
        SKIM_TRY(skim_assign(s, k, PF_IN_ACCEPTED));
        if (s->token.val == ',') {
            SKIM_NEXT();
            if (s->token.val != ')') {
                SKIM_TRY(skim_assign(s, k, PF_IN_ACCEPTED));
                if (s->token.val == ',')
                    SKIM_NEXT();
            }
        }
        SKIM_EXPECT(')');
        break;
    case TOK_IDENT: {
        JSAtom atom = s->token.u.ident.atom;

        if (s->token.u.ident.is_reserved || atom == JS_ATOM_eval || atom == JS_ATOM_let || atom == JS_ATOM_await || atom == JS_ATOM_yield ||
            (atom == JS_ATOM_arguments && !k->func->arguments_allowed))
            return -1;
        if (token_is_pseudo_keyword(s, JS_ATOM_async) && peek_token(s, true) == TOK_FUNCTION) {
            SKIM_TRY(skim_function(s, k, JS_PARSE_FUNC_EXPR, JS_FUNC_NORMAL));
            break;
        }
        SKIM_TRY(skim_ref(s, k, atom));
        kind = atom == JS_ATOM_arguments ? SKIM_VALUE : SKIM_NAME;
        SKIM_NEXT();
        break;
    }
    case '{':
        SKIM_TRY(skim_object(s, k));
        break;
    case '[':
        for (;;) { /* the token is the '[' or a ',' */
            SKIM_TRY(skim_plain_elements(s));
            if (s->token.val == ']')
                break;
            SKIM_NEXT();
            if (s->token.val == ',')
                continue;
            if (s->token.val == ']')
                break;
            if (s->token.val == TOK_ELLIPSIS)
                SKIM_NEXT();
            SKIM_TRY(skim_assign(s, k, PF_IN_ACCEPTED));
            if (s->token.val != ',')
                break;
        }
        SKIM_EXPECT(']');
        break;
    case TOK_NEW:
        SKIM_NEXT();
        if (s->token.val == '.') {
            SKIM_NEXT();
            if (!token_is_pseudo_keyword(s, JS_ATOM_target) || !k->func->new_target_allowed)
                return -1;
            if (k->func->arrow)
                SKIM_TRY(skim_ref(s, k, JS_ATOM_new_target));
            SKIM_NEXT();
        } else {
            SKIM_TRY(skim_enter(s, k));
            SKIM_TRY(skim_postfix(s, k, false));
            k->depth--;
            if (s->token.val == '(')
                SKIM_TRY(skim_arguments(s, k));
        }
        break;
    default:
        return -1;
    }
    for (;;) {
        switch (s->token.val) {
        case TOK_QUESTION_MARK_DOT:
            if (!call)
                return -1;
            SKIM_NEXT();
            chain = true;
            if (s->token.val == '(')
                goto arguments;
            if (s->token.val == '[')
                goto index;
            goto property;
        case '.':
            SKIM_NEXT();
        property:
            if (s->token.val == TOK_PRIVATE_NAME) {
                if (super)
                    return -1;
                SKIM_TRY(skim_ref(s, k, s->token.u.ident.atom));
                k->private_uses++;
            } else if (!token_is_ident(s->token.val)) {
                return -1;
            }
            super = false;
            SKIM_NEXT();
            kind = SKIM_PLACE;
            break;
        case '[':
        index:
            SKIM_NEXT();
            SKIM_TRY(skim_expr(s, k, PF_IN_ACCEPTED));
            SKIM_EXPECT(']');
            super = false;
            kind = SKIM_PLACE;
            break;
        case '(':
            if (!call)
                return kind;
        arguments:
            SKIM_TRY(skim_arguments(s, k));
            kind = SKIM_VALUE;
            break;
        case TOK_TEMPLATE:
            if (chain)
                return -1;
            SKIM_TRY(skim_template(s, k, true));
            kind = SKIM_VALUE;
            break;
        default:
            return chain ? SKIM_VALUE : kind;
        }
    }
}

/* `operand`: of a unary operator, which leaves a `**` after it to that one: `-a ** b` is an error. */
static int skim_unary_of(JSParseState *s, JSSkim *k, bool operand)
{
    int kind, tok = s->token.val;

    switch (tok) {
    case TOK_AWAIT:
        if (!(s->cur_func->func_kind & JS_FUNC_ASYNC) || !s->cur_func->in_function_body)
            return -1;
        /* fall thru */
    case '+': case '-': case '!': case '~': case TOK_VOID: case TOK_TYPEOF: case TOK_DELETE: {
        const int private_uses = k->private_uses;

        SKIM_TRY(skim_enter(s, k));
        SKIM_NEXT();
        kind = skim_unary_of(s, k, true);
        SKIM_TRY(kind);
        k->depth--;
        if (s->token.val == TOK_POW || (tok == TOK_DELETE && (kind == SKIM_NAME || k->private_uses != private_uses)))
            return -1;
        return SKIM_VALUE;
    }
    case TOK_INC: case TOK_DEC:
        SKIM_NEXT();
        kind = skim_unary_of(s, k, true);
        if (kind <= SKIM_VALUE)
            return -1;
        skim_assigned(k, kind);
        kind = SKIM_VALUE;
        break;
    default:
        kind = skim_postfix(s, k, true);
        SKIM_TRY(kind);
        if (!s->got_lf && (s->token.val == TOK_INC || s->token.val == TOK_DEC)) {
            if (kind == SKIM_VALUE)
                return -1;
            skim_assigned(k, kind);
            SKIM_NEXT();
            kind = SKIM_VALUE;
        }
        break;
    }
    if (s->token.val == TOK_POW && !operand) {
        SKIM_TRY(skim_enter(s, k));
        SKIM_NEXT();
        SKIM_TRY(skim_unary_of(s, k, false));
        k->depth--;
        kind = SKIM_VALUE;
    }
    return kind;
}

static int skim_unary(JSParseState *s, JSSkim *k)
{
    return skim_unary_of(s, k, false);
}

/* `#x in a` and the operators after it; the token is that name. */
static no_inline int skim_private_in(JSParseState *s, JSSkim *k, int flags)
{
    int opcode, prec;
    bool alone = true; /* `#x in a < b` is not an expression */

    if (!(flags & PF_IN_ACCEPTED) || peek_token(s, false) != TOK_IN)
        return -1;
    SKIM_TRY(skim_ref(s, k, s->token.u.ident.atom));
    SKIM_NEXT();
    SKIM_EXPECT(TOK_IN);
    SKIM_TRY(skim_unary(s, k));
    while ((prec = js_binary_operator(s->token.val, flags, &opcode)) != 0) {
        if (alone && prec == 4)
            return -1;
        alone &= prec < 4;
        SKIM_NEXT();
        SKIM_TRY(skim_unary(s, k));
    }
    return SKIM_VALUE;
}

static inline int skim_binary(JSParseState *s, JSSkim *k, int flags)
{
    int opcode, kind;

    if (unlikely(s->token.val == TOK_PRIVATE_NAME))
        return skim_private_in(s, k, flags);
    kind = skim_unary(s, k);
    SKIM_TRY(kind);
    while (js_binary_operator(s->token.val, flags, &opcode)) {
        SKIM_NEXT();
        SKIM_TRY(skim_unary(s, k));
        kind = SKIM_VALUE;
    }
    return kind;
}

static int skim_assign(JSParseState *s, JSSkim *k, int flags)
{
    int kind, tok = s->token.val, refs = 0, recs = 0, rec_names = 0;
    const bool literal = tok == '{' || tok == '[', cover = k->cover;
    JSParsePos start;

    SKIM_TRY(skim_enter(s, k));
    if (literal) {
        js_parse_get_pos(s, &start);
        refs = k->ref_count;
        recs = k->rec_count;
        rec_names = k->rec_name_count;
    }
    if (tok == TOK_YIELD) {
        if (!(s->cur_func->func_kind & JS_FUNC_GENERATOR) || !s->cur_func->in_function_body)
            return -1;
        SKIM_NEXT();
        tok = s->token.val;
        if (tok != ';' && tok != ')' && tok != ']' && tok != '}' && tok != ',' && tok != ':' && !s->got_lf) {
            if (tok == '*')
                SKIM_NEXT();
            SKIM_TRY(skim_assign(s, k, flags));
        }
        goto done;
    }
    if (tok == '(') {
        if (js_paren_may_start_arrow(s) && js_parse_scan_parens(s, NULL, true, !s->scan_all) == TOK_ARROW) {
            SKIM_TRY(skim_function(s, k, JS_PARSE_FUNC_ARROW, JS_FUNC_NORMAL));
            goto done;
        }
        if (s->token.val != '(') /* the scan could not go back */
            return -1;
    } else if (tok == TOK_IDENT) {
        int next = peek_token(s, true);

        if (token_is_pseudo_keyword(s, JS_ATOM_async) && next != TOK_FUNCTION && next != '\n') {
            if (next != '(' && next != TOK_IDENT) {
                /* a variable of this name */
            } else {
                JSParsePos pos;

                js_parse_get_pos(s, &pos);
                SKIM_NEXT();
                if ((s->token.val == '(' && js_paren_may_start_arrow(s) && js_parse_scan_parens(s, NULL, true, !s->scan_all) == TOK_ARROW) ||
                    (s->token.val == TOK_IDENT && !s->token.u.ident.is_reserved && peek_token(s, true) == TOK_ARROW)) {
                    SKIM_TRY(skim_function(s, k, JS_PARSE_FUNC_ARROW, JS_FUNC_ASYNC));
                    goto done;
                }
                if (js_parse_seek_token(s, &pos))
                    return -1;
            }
        } else if (next == TOK_ARROW) {
            SKIM_TRY(skim_function(s, k, JS_PARSE_FUNC_ARROW, JS_FUNC_NORMAL));
            goto done;
        }
    }
    kind = skim_binary(s, k, flags);
    SKIM_TRY(kind);
    tok = s->token.val;
    if (tok == TOK_LAND || tok == TOK_LOR) {
        do {
            SKIM_NEXT();
            SKIM_TRY(skim_binary(s, k, flags));
        } while (s->token.val == TOK_LAND || s->token.val == TOK_LOR);
        if (s->token.val == TOK_DOUBLE_QUESTION_MARK)
            return -1;
        kind = SKIM_VALUE;
    } else if (tok == TOK_DOUBLE_QUESTION_MARK) {
        do {
            SKIM_NEXT();
            SKIM_TRY(skim_binary(s, k, flags));
        } while (s->token.val == TOK_DOUBLE_QUESTION_MARK);
        if (s->token.val == TOK_LAND || s->token.val == TOK_LOR)
            return -1;
        kind = SKIM_VALUE;
    }
    if (s->token.val == '?') {
        SKIM_NEXT();
        SKIM_TRY(skim_assign(s, k, PF_IN_ACCEPTED));
        SKIM_EXPECT(':');
        SKIM_TRY(skim_assign(s, k, flags & PF_IN_ACCEPTED));
        kind = SKIM_VALUE;
    }
    tok = s->token.val;
    if (tok == '=' || (tok >= TOK_MUL_ASSIGN && tok <= TOK_POW_ASSIGN) || (tok >= TOK_LAND_ASSIGN && tok <= TOK_DOUBLE_QUESTION_MARK_ASSIGN)) {
        if (kind == SKIM_VALUE) {
            /* a pattern inside one would be read twice each time, and the time double with every level */
            if (tok != '=' || !literal || k->reread || js_parse_seek_token(s, &start))
                return -1;
            /* it was a pattern */
            k->ref_count = refs;
            k->rec_count = recs;
            k->rec_name_count = rec_names;
            k->cover = cover;
            k->reread = true;
            SKIM_TRY(skim_pattern(s, k, SKIM_TARGET));
            k->reread = false;
            if (s->token.val != '=')
                return -1;
        }
        skim_assigned(k, kind);
        SKIM_NEXT();
        SKIM_TRY(skim_assign(s, k, flags));
        kind = SKIM_VALUE;
    }
    k->depth--;
    return kind;
 done:
    k->depth--;
    return SKIM_VALUE;
}

static int skim_expr(JSParseState *s, JSSkim *k, int flags)
{
    int kind = skim_assign(s, k, flags);

    SKIM_TRY(kind);
    while (s->token.val == ',') {
        SKIM_NEXT();
        SKIM_TRY(skim_assign(s, k, flags));
        kind = SKIM_VALUE;
    }
    return kind;
}

static int skim_parens(JSParseState *s, JSSkim *k)
{
    SKIM_EXPECT('(');
    SKIM_TRY(skim_expr(s, k, PF_IN_ACCEPTED));
    SKIM_EXPECT(')');
    return 0;
}

static int skim_semi(JSParseState *s)
{
    if (s->token.val == ';')
        return next_token(s) ? -1 : 0;
    return s->token.val == '}' || s->got_lf ? 0 : -1;
}

static int skim_block(JSParseState *s, JSSkim *k)
{
    JSSkimScope sc;

    SKIM_EXPECT('{');
    skim_open(k, &sc);
    while (s->token.val != '}')
        SKIM_TRY(skim_statement(s, k, DECL_MASK_ALL));
    skim_close(k, &sc);
    SKIM_NEXT();
    return 0;
}

/* The declarations after `var`, `let` or `const`. */
static int skim_vars(JSParseState *s, JSSkim *k, int flags, int tok)
{
    for (;;) {
        if (s->token.val == '{' || s->token.val == '[') {
            SKIM_TRY(skim_pattern(s, k, tok));
            if (s->token.val != '=')
                return -1;
        } else {
            SKIM_TRY(skim_declare(s, k, tok));
            SKIM_NEXT();
        }
        if (s->token.val == '=') {
            SKIM_NEXT();
            SKIM_TRY(skim_assign(s, k, flags));
        } else if (tok == TOK_CONST) {
            return -1;
        }
        if (s->token.val != ',')
            return 0;
        SKIM_NEXT();
    }
}

/* The statement of a loop. */
static int skim_loop_body(JSParseState *s, JSSkim *k)
{
    k->func->loops++;
    SKIM_TRY(skim_statement(s, k, 0));
    k->func->loops--;
    return 0;
}

static int skim_for(JSParseState *s, JSSkim *k)
{
    JSSkimScope sc;
    int bits = 0, tok, is;

    SKIM_NEXT();
    if (s->token.val != '(') /* for await */
        return -1;
    js_parse_skip_parens_token(s, &bits, false);
    SKIM_EXPECT('(');
    skim_open(k, &sc);
    tok = s->token.val;
    is = is_let(s, DECL_MASK_OTHER);
    SKIM_TRY(is);
    if (is)
        tok = TOK_LET;
    else if (token_is_pseudo_keyword(s, JS_ATOM_let) || token_is_pseudo_keyword(s, JS_ATOM_using) || token_is_pseudo_keyword(s, JS_ATOM_async))
        return -1;
    if (!(bits & SKIP_HAS_SEMI)) {
        if (tok == TOK_VAR || tok == TOK_LET || tok == TOK_CONST) {
            SKIM_NEXT();
            if (s->token.val == '{' || s->token.val == '[') {
                SKIM_TRY(skim_pattern(s, k, tok));
            } else {
                SKIM_TRY(skim_declare(s, k, tok));
                SKIM_NEXT();
            }
        } else {
            int kind;

            if (tok == '{' || tok == '[' || (kind = skim_postfix(s, k, true)) <= SKIM_VALUE)
                return -1;
            skim_assigned(k, kind);
        }
        if (token_is_pseudo_keyword(s, JS_ATOM_of)) {
            SKIM_NEXT();
            SKIM_TRY(skim_assign(s, k, PF_IN_ACCEPTED));
        } else {
            SKIM_EXPECT(TOK_IN);
            SKIM_TRY(skim_expr(s, k, PF_IN_ACCEPTED));
        }
    } else {
        if (tok == TOK_VAR || tok == TOK_LET || tok == TOK_CONST) {
            SKIM_NEXT();
            SKIM_TRY(skim_vars(s, k, 0, tok));
        } else if (tok != ';') {
            SKIM_TRY(skim_expr(s, k, 0));
        }
        SKIM_EXPECT(';');
        if (s->token.val != ';')
            SKIM_TRY(skim_expr(s, k, PF_IN_ACCEPTED));
        SKIM_EXPECT(';');
        if (s->token.val != ')')
            SKIM_TRY(skim_expr(s, k, PF_IN_ACCEPTED));
    }
    SKIM_EXPECT(')');
    SKIM_TRY(skim_loop_body(s, k));
    skim_close(k, &sc);
    return 0;
}

static int skim_switch(JSParseState *s, JSSkim *k)
{
    JSSkimScope sc;
    bool has_default = false, in_case = false;

    SKIM_NEXT();
    SKIM_TRY(skim_parens(s, k));
    SKIM_EXPECT('{');
    skim_open(k, &sc);
    k->func->switches++;
    while (s->token.val != '}') {
        if (s->token.val == TOK_CASE) {
            SKIM_NEXT();
            SKIM_TRY(skim_expr(s, k, PF_IN_ACCEPTED));
            SKIM_EXPECT(':');
            in_case = true;
        } else if (s->token.val == TOK_DEFAULT) {
            if (has_default)
                return -1;
            SKIM_NEXT();
            SKIM_EXPECT(':');
            has_default = in_case = true;
        } else {
            if (!in_case)
                return -1;
            SKIM_TRY(skim_statement(s, k, DECL_MASK_ALL));
        }
    }
    k->func->switches--;
    skim_close(k, &sc);
    SKIM_NEXT();
    return 0;
}

static int skim_try(JSParseState *s, JSSkim *k)
{
    bool handled = false;

    SKIM_NEXT();
    SKIM_TRY(skim_block(s, k));
    if (s->token.val == TOK_CATCH) {
        JSSkimScope sc;

        SKIM_NEXT();
        skim_open(k, &sc); /* the parameter and the block in one: a name in both is an error, or for the parser to judge */
        if (s->token.val == '(') {
            SKIM_NEXT();
            if (s->token.val == '{' || s->token.val == '[') {
                SKIM_TRY(skim_pattern(s, k, TOK_LET));
            } else {
                SKIM_TRY(skim_declare(s, k, TOK_LET));
                SKIM_NEXT();
            }
            SKIM_EXPECT(')');
        }
        SKIM_EXPECT('{');
        while (s->token.val != '}')
            SKIM_TRY(skim_statement(s, k, DECL_MASK_ALL));
        skim_close(k, &sc);
        SKIM_NEXT();
        handled = true;
    }
    if (s->token.val == TOK_FINALLY) {
        SKIM_NEXT();
        return skim_block(s, k);
    }
    return handled ? 0 : -1;
}

static int skim_jump(JSParseState *s, JSSkim *k)
{
    bool is_break = s->token.val == TOK_BREAK;
    const JSSkimFunc *f = k->func;

    SKIM_NEXT();
    if (!s->got_lf && s->token.val == TOK_IDENT) {
        const JSSkimLabel *l;

        if (s->token.u.ident.is_reserved)
            return -1;
        for (l = f->labels; l; l = l->prev) {
            if (k->name[l->name].atom == s->token.u.ident.atom)
                break;
        }
        if (!l || (!is_break && !l->loop))
            return -1;
        SKIM_NEXT();
    } else if (!f->loops && !(is_break && f->switches)) {
        return -1;
    }
    return skim_semi(s);
}

static int skim_statement(JSParseState *s, JSSkim *k, int decl_mask)
{
    int tok = s->token.val, r;

    if (js_work_parse(s))
        return -1;
    SKIM_TRY(skim_enter(s, k));
    switch (tok) {
    case '{':
        SKIM_TRY(skim_block(s, k));
        break;
    case ';':
        SKIM_NEXT();
        break;
    case TOK_RETURN:
        if (s->cur_func->func_type == JS_PARSE_FUNC_CLASS_STATIC_INIT)
            return -1;
        SKIM_NEXT();
        if (s->token.val != ';' && s->token.val != '}' && !s->got_lf)
            SKIM_TRY(skim_expr(s, k, PF_IN_ACCEPTED));
        SKIM_TRY(skim_semi(s));
        break;
    case TOK_THROW:
        SKIM_NEXT();
        if (s->got_lf)
            return -1;
        SKIM_TRY(skim_expr(s, k, PF_IN_ACCEPTED));
        SKIM_TRY(skim_semi(s));
        break;
    case TOK_LET: case TOK_CONST:
    lexical:
        if (!(decl_mask & DECL_MASK_OTHER))
            return -1;
        /* fall thru */
    case TOK_VAR:
        SKIM_NEXT();
        SKIM_TRY(skim_vars(s, k, PF_IN_ACCEPTED, tok));
        SKIM_TRY(skim_semi(s));
        break;
    case TOK_IF: {
        /* a function without a block has one of its own */
        const int mask = s->cur_func->is_strict_mode ? 0 : DECL_MASK_FUNC;
        JSSkimScope sc;

        SKIM_NEXT();
        skim_open(k, &sc);
        SKIM_TRY(skim_parens(s, k));
        SKIM_TRY(skim_statement(s, k, mask));
        if (s->token.val == TOK_ELSE) {
            SKIM_NEXT();
            SKIM_TRY(skim_statement(s, k, mask));
        }
        skim_close(k, &sc);
        break;
    }
    case TOK_WHILE:
        SKIM_NEXT();
        SKIM_TRY(skim_parens(s, k));
        SKIM_TRY(skim_loop_body(s, k));
        break;
    case TOK_DO:
        SKIM_NEXT();
        SKIM_TRY(skim_loop_body(s, k));
        SKIM_EXPECT(TOK_WHILE);
        SKIM_TRY(skim_parens(s, k));
        if (s->token.val == ';')
            SKIM_NEXT();
        break;
    case TOK_FOR:
        SKIM_TRY(skim_for(s, k));
        break;
    case TOK_BREAK: case TOK_CONTINUE:
        SKIM_TRY(skim_jump(s, k));
        break;
    case TOK_SWITCH:
        SKIM_TRY(skim_switch(s, k));
        break;
    case TOK_TRY:
        SKIM_TRY(skim_try(s, k));
        break;
    case TOK_FUNCTION:
        if (!(decl_mask & DECL_MASK_FUNC) || (!(decl_mask & DECL_MASK_OTHER) && peek_token(s, false) == '*'))
            return -1;
        SKIM_TRY(skim_function(s, k, JS_PARSE_FUNC_VAR, JS_FUNC_NORMAL));
        break;
    case TOK_IDENT:
        if (s->token.u.ident.is_reserved)
            return -1;
        if (peek_token(s, false) == ':') {
            JSSkimLabel l;
            JSSkimLabel *o;

            l.name = skim_name(s, k, s->token.u.ident.atom);
            SKIM_TRY(l.name);
            for (o = k->func->labels; o; o = o->prev) {
                if (o->name == l.name)
                    return -1;
            }
            SKIM_NEXT();
            SKIM_NEXT();
            if (s->token.val == TOK_FUNCTION)
                return -1;
            l.loop = s->token.val == TOK_FOR || s->token.val == TOK_DO || s->token.val == TOK_WHILE;
            l.before_label = s->token.val == TOK_IDENT && !s->token.u.ident.is_reserved && peek_token(s, false) == ':';
            l.prev = k->func->labels;
            for (o = l.prev; l.loop && o && o->before_label; o = o->prev)
                o->loop = true;
            k->func->labels = &l;
            SKIM_TRY(skim_statement(s, k, 0));
            k->func->labels = l.prev;
            break;
        }
        if (token_is_pseudo_keyword(s, JS_ATOM_let)) {
            r = is_let(s, decl_mask);
            if (r <= 0)
                return -1;
            tok = TOK_LET;
            goto lexical;
        }
        if (is_using(s, false))
            return -1;
        if (token_is_pseudo_keyword(s, JS_ATOM_async) && peek_token(s, true) == TOK_FUNCTION) {
            if (!(decl_mask & DECL_MASK_OTHER))
                return -1;
            SKIM_TRY(skim_function(s, k, JS_PARSE_FUNC_VAR, JS_FUNC_NORMAL));
            break;
        }
        goto expression;
    case TOK_AWAIT: /* `await using` is for the parser */
        if (peek_token(s, true) == TOK_IDENT) {
            const uint8_t *p = s->buf_ptr;
            while (*p == ' ')
                p++;
            if (*p == '\\' || *p == '/' || (!strncmp((const char *)p, "using", 5) && p[5] < 0x80 && !lre_js_is_ident_next(p[5])))
                return -1;
        }
        goto expression;
    case TOK_CLASS:
        if (!(decl_mask & DECL_MASK_OTHER))
            return -1;
        SKIM_TRY(skim_class(s, k, false));
        break;
    case TOK_WITH: case TOK_EXPORT: case TOK_ENUM:
        return -1;
    case TOK_DEBUGGER:
        SKIM_NEXT();
        SKIM_TRY(skim_semi(s));
        break;
    default:
    expression:
        SKIM_TRY(skim_expr(s, k, PF_IN_ACCEPTED));
        SKIM_TRY(skim_semi(s));
        break;
    }
    k->depth--;
    return 0;
}

/* The statements of a function, up to its last '}', which stays the token. */
static int skim_body(JSParseState *s, JSSkim *k)
{
    JSSkimScope sc;

    skim_open(k, &sc);
    sc.place = k->func->place; /* a parameter cannot be declared again as a lexical variable */
    while (s->token.val != '}') {
        if (s->token.val == TOK_FUNCTION || (token_is_pseudo_keyword(s, JS_ATOM_async) && peek_token(s, true) == TOK_FUNCTION))
            SKIM_TRY(skim_function(s, k, JS_PARSE_FUNC_STATEMENT, JS_FUNC_NORMAL));
        else
            SKIM_TRY(skim_statement(s, k, DECL_MASK_ALL));
    }
    skim_close(k, &sc);
    return 0;
}

/* Completes the record of a function that was closed. */
static int skim_record(JSParseState *s, JSSkim *k, JSSkimRec *r, const JSSkimFunc *f, const JSParsePos *end, int name_first, bool home)
{
    int n = k->ref_count - f->ref;

    if (js_resize_array(s->ctx, (void **)&k->rec_name, sizeof(k->rec_name[0]), &k->rec_name_size, k->rec_name_count + n))
        return -1;
    if (n)
        memcpy(k->rec_name + k->rec_name_count, k->ref + f->ref, n * sizeof(k->ref[0]));
    r->end = end->ptr - s->buf_start;
    r->next = k->rec_count;
    r->name_first = name_first;
    r->name = k->rec_name_count;
    r->name_end = k->rec_name_count += n;
    r->line = end->line_num;
    r->col = end->col_num;
    r->last_line = end->last_line_num;
    r->last_col = end->last_col_num;
    r->eol = end->ptr - end->eol;
    r->mark = end->ptr - end->mark;
    r->line_start = end->ptr - end->line_start;
    r->got_lf = end->got_lf;
    r->home = home;
    return 0;
}

/* The parameters of the function that was opened; the last token stays, a ')' or the only name of an arrow function. */
static int skim_params(JSParseState *s, JSSkim *k, JSSkimFunc *f, JSParseFunctionEnum type)
{
    int params = 0;
    bool rest = false;

    if (f->arrow && s->token.val == TOK_IDENT)
        return skim_declare(s, k, SKIM_PARAM);
    SKIM_EXPECT('(');
    while (s->token.val != ')') {
        if (s->token.val == TOK_ELLIPSIS) {
            SKIM_NEXT();
            rest = true;
            f->simple = false;
        }
        if (s->token.val == '{' || s->token.val == '[')
            f->simple = false;
        SKIM_TRY(skim_element(s, k, SKIM_PARAM));
        params++;
        if (s->token.val == '=') {
            if (rest)
                return -1;
            f->simple = false;
            SKIM_NEXT();
            SKIM_TRY(skim_assign(s, k, PF_IN_ACCEPTED));
        }
        if (s->token.val == ')')
            break;
        if (rest)
            return -1;
        SKIM_EXPECT(',');
    }
    if ((type == JS_PARSE_FUNC_GETTER && params != 0) || (type == JS_PARSE_FUNC_SETTER && (params != 1 || rest)))
        return -1;
    /* the parameters see each other, but no variable of the body */
    skim_drop_vars(k, f, f->ref);
    f->body_ref = k->ref_count;
    return 0;
}

/* A function inside the one that is skimmed; the token is where js_parse_function_decl2 begins. */
static int skim_function(JSParseState *s, JSSkim *k, JSParseFunctionEnum type, JSFunctionKindEnum kind)
{
    JSFunctionDef *fd = s->cur_func;
    const bool strict = fd->is_strict_mode, in_body = fd->in_function_body, had_strict = fd->has_use_strict;
    const uint8_t func_kind = fd->func_kind, func_type = fd->func_type;
    const bool arrow = type == JS_PARSE_FUNC_ARROW;
    JSAtom self = JS_ATOM_NULL;
    JSSkimFunc f;
    JSParsePos end;
    int rec, rec_name;
    const bool cover = k->cover;
    bool home;

    SKIM_TRY(skim_enter(s, k));
    if (type == JS_PARSE_FUNC_STATEMENT || type == JS_PARSE_FUNC_VAR || type == JS_PARSE_FUNC_EXPR) {
        if (s->token.val == TOK_IDENT) { /* async */
            SKIM_NEXT();
            kind = JS_FUNC_ASYNC;
        }
        SKIM_NEXT();
        if (s->token.val == '*') {
            SKIM_NEXT();
            kind |= JS_FUNC_GENERATOR;
        }
        if (s->token.val != '(') {
            JSAtom atom = s->token.u.ident.atom;

            if (!skim_can_bind(s))
                return -1;
            if (type == JS_PARSE_FUNC_EXPR) {
                int n = skim_name(s, k, atom);
                SKIM_TRY(n);
                self = atom; /* the names have it */
            } else if (type == JS_PARSE_FUNC_STATEMENT) {
                SKIM_TRY(skim_declare_var(s, k, atom));
            } else {
                SKIM_TRY(skim_declare_lex(s, k, atom, !strict && kind == JS_FUNC_NORMAL));
            }
            SKIM_NEXT();
        } else if (type != JS_PARSE_FUNC_EXPR) {
            return -1;
        }
    }
    skim_open_function(k, &f, arrow);
    f.new_target_allowed = !arrow || f.prev->new_target_allowed;
    f.super_allowed = arrow ? f.prev->super_allowed : type == JS_PARSE_FUNC_METHOD || type == JS_PARSE_FUNC_GETTER || type == JS_PARSE_FUNC_SETTER ||
        type == JS_PARSE_FUNC_CLASS_CONSTRUCTOR || type == JS_PARSE_FUNC_DERIVED_CLASS_CONSTRUCTOR;
    f.super_call_allowed = arrow ? f.prev->super_call_allowed : type == JS_PARSE_FUNC_DERIVED_CLASS_CONSTRUCTOR;
    f.arguments_allowed = !arrow || f.prev->arguments_allowed;
    k->cover = false;
    if (type == JS_PARSE_FUNC_CLASS_CONSTRUCTOR)
        SKIM_TRY(skim_ref(s, k, JS_ATOM_class_fields_init));
    /* what the tokens depend on: `yield` and `await` stay reserved in the parameters of an arrow function */
    fd->in_function_body = false;
    fd->func_kind = arrow ? kind | func_kind : kind;
    fd->func_type = type;
    SKIM_TRY(skim_params(s, k, &f, type));
    if (next_token(s))
        return -1;
    fd->in_function_body = true;
    fd->func_kind = kind;
    if (arrow) {
        SKIM_EXPECT(TOK_ARROW);
        if (s->token.val != '{') {
            SKIM_TRY(skim_assign(s, k, PF_IN_ACCEPTED));
            goto done;
        }
    }
    SKIM_EXPECT('{');
    if (s->token.val == TOK_STRING) {
        if (js_parse_directives(s))
            return -1;
        /* the names before it were read as those of sloppy code */
        if (fd->is_strict_mode != strict || (fd->has_use_strict != had_strict && !f.simple))
            return -1;
        fd->has_use_strict = had_strict;
    }
    if (k->level < (int)countof(k->body))
        k->body[k->level] = s->token.ptr;
    k->level++;
    if (js_resize_array(s->ctx, (void **)&k->rec, sizeof(k->rec[0]), &k->rec_size, k->rec_count + 1))
        return -1;
    rec = k->rec_count++;
    rec_name = k->rec_name_count;
    k->rec[rec].start = s->token.ptr - s->buf_start;
    k->rec[rec].end = 0; /* not complete */
    SKIM_TRY(skim_body(s, k));
    k->level--;
    js_parse_get_pos(s, &end);
    if (next_token(s))
        return -1;
    home = skim_close_function(k, &f, self);
    if (!f.simple || end.ptr - s->buf_start - k->rec[rec].start < JS_SKIM_REC_MIN)
        k->rec_count -= k->rec_count == rec + 1;
    if (rec < k->rec_count)
        SKIM_TRY(skim_record(s, k, &k->rec[rec], &f, &end, rec_name, home));
    goto closed;
 done:
    skim_close_function(k, &f, self);
 closed:
    if (k->cover)
        return -1;
    k->cover = cover;
    fd->in_function_body = in_body;
    fd->func_kind = func_kind;
    fd->func_type = func_type;
    reparse_ident_token(s);
    k->depth--;
    return 0;
}

/* What a class declares under a private name; the token is that name. */
static int skim_private(JSParseState *s, JSSkim *k, const JSSkimScope *names, JSAtom atom, int what)
{
    int n = skim_name(s, k, atom), v;

    SKIM_TRY(n);
    v = k->name[n].lex;
    if (v >= names->lex) {
        /* the other half of a pair */
        if ((what & SKIM_MEMBER) || (k->lex[v].last ^ what) != (SKIM_GETTER | SKIM_SETTER))
            return -1;
        k->lex[v].last |= what;
        return 0;
    }
    v = skim_add_decl(s, &k->lex, &k->lex_count, &k->lex_size, n, v, what, false);
    SKIM_TRY(v);
    k->name[n].lex = v;
    return 0;
}

/* The value of a field, after the '=', or a static block, after the '{': code of a function of its own. */
static int skim_class_code(JSParseState *s, JSSkim *k, bool block)
{
    JSFunctionDef *fd = s->cur_func;
    const bool in_body = fd->in_function_body, cover = k->cover;
    const uint8_t func_kind = fd->func_kind, func_type = fd->func_type;
    JSSkimFunc f;

    skim_open_function(k, &f, false);
    f.new_target_allowed = f.super_allowed = true;
    fd->in_function_body = false;
    fd->func_kind = JS_FUNC_NORMAL;
    fd->func_type = block ? JS_PARSE_FUNC_CLASS_STATIC_INIT : JS_PARSE_FUNC_METHOD;
    k->cover = false;
    SKIM_NEXT();
    if (block) {
        fd->in_function_body = true;
        SKIM_TRY(skim_body(s, k));
        SKIM_NEXT();
    } else {
        SKIM_TRY(skim_assign(s, k, PF_IN_ACCEPTED));
    }
    if (k->cover)
        return -1;
    k->cover = cover;
    skim_close_function(k, &f, JS_ATOM_NULL);
    fd->in_function_body = in_body;
    fd->func_kind = func_kind;
    fd->func_type = func_type;
    if (block)
        reparse_ident_token(s);
    return 0;
}

/* One member of a class; the token is the first one of it. */
static int skim_member(JSParseState *s, JSSkim *k, const JSSkimScope *names, bool derived, bool *has_ctor)
{
    JSParseFunctionEnum type = JS_PARSE_FUNC_METHOD;
    JSFunctionKindEnum kind = JS_FUNC_NORMAL;
    bool is_static = false, marked = false, named = false, private = false;
    JSAtom atom = JS_ATOM_NULL;

    if (s->token.val == TOK_STATIC) {
        int next = peek_token(s, true);
        is_static = next != ';' && next != '}' && next != '(' && next != '=';
    }
    if (is_static) {
        SKIM_NEXT();
        if (s->token.val == '{')
            return skim_class_code(s, k, true);
        if (s->token.val == ';' || s->token.val == '=') { /* a field of this name */
            is_static = false;
            named = true;
        }
    }
    if (!named) {
        if (token_is_pseudo_keyword(s, JS_ATOM_get) || token_is_pseudo_keyword(s, JS_ATOM_set) ||
            (token_is_pseudo_keyword(s, JS_ATOM_async) && peek_token(s, true) != '\n')) {
            atom = s->token.u.ident.atom; /* one that is always there */
            SKIM_NEXT();
            named = s->token.val == ':' || s->token.val == ',' || s->token.val == '}' || s->token.val == '(' || s->token.val == '=' || s->token.val == ';';
            if (!named) {
                marked = true;
                if (atom == JS_ATOM_get) {
                    type = JS_PARSE_FUNC_GETTER;
                } else if (atom == JS_ATOM_set) {
                    type = JS_PARSE_FUNC_SETTER;
                } else {
                    kind = JS_FUNC_ASYNC;
                    if (s->token.val == '*') {
                        kind = JS_FUNC_ASYNC_GENERATOR;
                        SKIM_NEXT();
                    }
                }
                atom = JS_ATOM_NULL;
            }
        } else if (s->token.val == '*') {
            kind = JS_FUNC_GENERATOR;
            marked = true;
            SKIM_NEXT();
        }
    }
    if (!named) {
        if (token_is_ident(s->token.val) || s->token.val == TOK_PRIVATE_NAME) {
            int n = skim_name(s, k, s->token.u.ident.atom); /* which keeps it */

            SKIM_TRY(n);
            atom = k->name[n].atom;
            private = s->token.val == TOK_PRIVATE_NAME;
            SKIM_NEXT();
        } else if (s->token.val == TOK_STRING) {
            if (skim_string_is(s, "constructor") || skim_string_is(s, "prototype"))
                return -1;
            SKIM_NEXT();
        } else if (s->token.val == TOK_NUMBER) {
            SKIM_NEXT();
        } else if (s->token.val == '[') {
            SKIM_NEXT();
            SKIM_TRY(skim_expr(s, k, PF_IN_ACCEPTED));
            SKIM_EXPECT(']');
        } else {
            return -1;
        }
    }
    if ((marked && s->token.val != '(') || (atom == JS_ATOM_constructor && !is_static && marked) || (atom == JS_ATOM_prototype && is_static) ||
        atom == JS_ATOM_hash_constructor)
        return -1;
    if (private) {
        int what = s->token.val != '(' || type == JS_PARSE_FUNC_METHOD ? SKIM_MEMBER : type == JS_PARSE_FUNC_GETTER ? SKIM_GETTER : SKIM_SETTER;
        SKIM_TRY(skim_private(s, k, names, atom, what | (is_static ? SKIM_STATIC : 0)));
    }
    if (s->token.val == '(') {
        if (atom == JS_ATOM_constructor && !is_static) {
            if (*has_ctor)
                return -1;
            *has_ctor = true;
            type = derived ? JS_PARSE_FUNC_DERIVED_CLASS_CONSTRUCTOR : JS_PARSE_FUNC_CLASS_CONSTRUCTOR;
        }
        return skim_function(s, k, type, kind);
    }
    if (atom == JS_ATOM_constructor || atom == JS_ATOM_prototype)
        return -1;
    if (s->token.val == '=')
        SKIM_TRY(skim_class_code(s, k, false));
    return skim_semi(s);
}

/* A class; the token is `class`. The names of its members are read as js_parse_class does. */
static int skim_class(JSParseState *s, JSSkim *k, bool expr)
{
    JSFunctionDef *fd = s->cur_func;
    const bool strict = fd->is_strict_mode;
    bool derived = false, has_ctor = false;
    JSSkimScope outer, names;
    JSAtom atom = JS_ATOM_NULL;

    SKIM_TRY(skim_enter(s, k));
    fd->is_strict_mode = true;
    SKIM_NEXT();
    if (s->token.val == TOK_IDENT) {
        int n;

        if (!skim_can_bind(s))
            return -1;
        n = skim_name(s, k, s->token.u.ident.atom);
        SKIM_TRY(n);
        atom = k->name[n].atom;
        SKIM_NEXT();
    } else if (!expr) {
        return -1;
    }
    skim_open(k, &outer);
    if (s->token.val == TOK_EXTENDS) {
        derived = true;
        SKIM_NEXT();
        SKIM_TRY(skim_postfix(s, k, true));
    }
    if (atom != JS_ATOM_NULL)
        SKIM_TRY(skim_declare_lex(s, k, atom, false));
    SKIM_EXPECT('{');
    skim_open(k, &names);
    SKIM_TRY(skim_declare_lex(s, k, JS_ATOM_class_fields_init, false));
    while (s->token.val != '}') {
        if (s->token.val == ';')
            SKIM_NEXT();
        else
            SKIM_TRY(skim_member(s, k, &names, derived, &has_ctor));
    }
    skim_close(k, &names);
    SKIM_NEXT();
    skim_close(k, &outer);
    if (!expr)
        SKIM_TRY(skim_declare_lex(s, k, atom, false));
    fd->is_strict_mode = strict;
    k->depth--;
    return 0;
}

static void js_skim_free(JSContext *ctx, JSSkim *k)
{
    int i;

    if (!k)
        return;
    js_free_skim_inner(ctx->rt, k->old);
    for (i = 0; i < k->name_count; i++)
        JS_FreeAtom(ctx, k->name[i].atom);
    js_free(ctx, k->name);
    js_free(ctx, k->hash);
    js_free(ctx, k->ref);
    js_free(ctx, k->rec);
    js_free(ctx, k->rec_name);
    js_free(ctx, k->lex);
    js_free(ctx, k->var);
    js_free(ctx, k);
}

static JSSkim *js_skim_new(JSContext *ctx)
{
    return js_mallocz(ctx, sizeof(JSSkim));
}

static void js_skim_use_inner(JSSkim *k, const JSSkimInner *in, const uint8_t *base)
{
    k->inner = in;
    k->inner_base = base;
}

/* The record of the body that begins at `start`, or NULL. */
static const JSSkimRec *skim_find_inner(JSSkim *k, const JSSkimInner *in, const uint8_t *base, const uint8_t *start)
{
    uint32_t at = start - base, lo = 0, hi, mid;

    if (!in)
        return NULL;
    hi = in->count;
    while (lo < hi) {
        mid = (lo + hi) >> 1;
        if (in->rec[mid].start < at)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (lo == in->count || in->rec[lo].start != at || in->rec[lo].end == 0)
        return NULL;
    k->found_in = in;
    k->found_base = base;
    return &in->rec[lo];
}

/* The function `fd` was skimmed before: goes to its last '}'. */
static __exception int skim_take_inner(JSParseState *s, JSFunctionDef *fd, const JSSkimRec *r)
{
    const JSAtom *names = js_skim_inner_names(s->skim->found_in);
    JSParsePos pos;
    uint32_t i;

    for (i = r->name; i < r->name_end; i++) {
        if (js_tdz_add_name(s->ctx, fd, names[i] & ~JS_SKIM_ASSIGNED, fd->scope_level, false, (names[i] & JS_SKIM_ASSIGNED) != 0))
            return -1;
    }
    if (r->home)
        fd->need_home_object = true;
    pos.ptr = s->skim->found_base + r->end;
    pos.line_num = r->line;
    pos.col_num = r->col;
    pos.last_line_num = r->last_line;
    pos.last_col_num = r->last_col;
    pos.eol = pos.ptr - r->eol;
    pos.mark = pos.ptr - r->mark;
    pos.line_start = pos.ptr - r->line_start;
    pos.got_lf = r->got_lf;
    return js_parse_seek_token(s, &pos);
}

static JSAtom skim_marked_name(const JSSkim *k, int ref)
{
    return k->name[SKIM_REF_NAME(ref)].atom | (ref & SKIM_REF_ASSIGNED ? JS_SKIM_ASSIGNED : 0);
}

/* A copy of records, with the numbers in them counted from the first one. `from`: what their names are in, or NULL for those of the skim. */
static JSSkimInner *js_skim_copy_records(JSParseState *s, const JSSkimInner *from, const JSSkimRec *r, uint32_t first, uint32_t count, uint32_t name_first,
                                         uint32_t name_count, uint32_t base)
{
    const JSSkim *k = s->skim;
    JSSkimInner *in = js_malloc(s->ctx, sizeof(*in) + count * sizeof(in->rec[0]) + name_count * sizeof(JSAtom));
    JSAtom *names;
    uint32_t i;

    if (!in)
        return NULL;
    in->count = count;
    in->name_count = name_count;
    for (i = 0; i < count; i++) {
        JSSkimRec *d = &in->rec[i];

        *d = r[i];
        d->start -= base;
        if (d->end == 0)
            continue;
        d->end -= base;
        d->next -= first;
        d->name_first -= name_first;
        d->name -= name_first;
        d->name_end -= name_first;
    }
    names = js_skim_inner_names(in);
    for (i = 0; i < name_count; i++) {
        names[i] = from ? js_skim_inner_names(from)[name_first + i] : skim_marked_name(k, k->rec_name[i]);
        JS_DupAtom(s->ctx, names[i] & ~JS_SKIM_ASSIGNED);
    }
    return in;
}

/* Gives the function that js_skim_body skimmed, whose text begins at `ptr`, the records of those inside it. */
static __exception int js_skim_keep_inner(JSParseState *s, JSSkimPos *at, const uint8_t *ptr)
{
    const JSSkim *k = s->skim;
    const JSSkimRec *r = k->found;

    if (r) {
        const uint32_t first = r + 1 - k->found_in->rec;

        if (r->next > first)
            at->inner = js_skim_copy_records(s, k->found_in, r + 1, first, r->next - first, r->name_first, r->name - r->name_first, ptr - k->found_base);
        return r->next > first && !at->inner ? -1 : 0;
    }
    if (k->rec_count == 0)
        return 0;
    at->inner = js_skim_copy_records(s, NULL, k->rec, 0, k->rec_count, 0, k->rec_name_count, ptr - s->buf_start);
    return at->inner ? 0 : -1;
}

#ifdef QJS_LATE_CHECK
/* The skim that a record saves gives the same. */
static void skim_check_inner(const JSParseState *s, const JSFunctionDef *fd, const JSSkimRec *r)
{
    const JSSkim *k = s->skim;
    const JSAtom *names = js_skim_inner_names(k->found_in);
    uint32_t i;

    JS_LATE_ASSERT(s->token.val == '}' && s->token.ptr == k->found_base + r->end && s->token.line_num == r->line && s->token.col_num == r->col &&
                   s->last_line_num == r->last_line && s->last_col_num == r->last_col && s->got_lf == r->got_lf && s->token.ptr - s->eol == r->eol &&
                   s->token.ptr - s->mark == r->mark && s->token.ptr - s->line_start == r->line_start && k->ref_count == (int)(r->name_end - r->name) &&
                   fd->need_home_object >= r->home);
    for (i = r->name; i < r->name_end; i++)
        JS_LATE_ASSERT(skim_marked_name(k, k->ref[i - r->name]) == names[i]);
}
#endif

/* Skims the body of the function; the token is the first one in it. With `params`, the place of a '(', the parameters come first. Returns 1 with the token at its last '}' and the names in fd->tdz_names, 0 with
   the token as it was if the parser has to read it, or -1 on error. */
static int js_skim_body(JSParseState *s, JSFunctionDef *fd, const JSParsePos *params)
{
    JSContext *ctx = s->ctx;
    JSSkim *k = s->skim;
    const bool strict = fd->is_strict_mode, had_strict = fd->has_use_strict;
    const uint8_t func_kind = fd->func_kind, func_type = fd->func_type;
    const uint8_t *start = s->token.ptr;
    JSSkimFunc f;
    JSParsePos pos;
    int i, r;

    for (i = 0; i < k->refused_count; i++) {
        if (k->refused[i] == start)
            return 0;
    }
    for (i = 0; i < k->whole_count; i++) {
        if (start >= k->whole[i].start && start < k->whole[i].end)
            return 0;
    }
    k->found = params ? NULL : skim_find_inner(k, k->old, s->buf_start, start);
    if (!k->found && !params)
        k->found = skim_find_inner(k, k->inner, k->inner_base, start);
#ifndef QJS_LATE_CHECK
    if (k->found)
        return skim_take_inner(s, fd, k->found) ? -1 : 1;
#endif
    if (!k->hash) { /* the first body: most functions have none in them */
        k->hash = js_mallocz(ctx, sizeof(k->hash[0]) * 256);
        if (!k->hash)
            return -1;
        k->hash_mask = 255;
    }
    js_parse_get_pos(s, &pos);
    k->rec_count = k->rec_name_count = 0;
    k->ref_count = k->lex_count = k->var_count = k->depth = k->level = 0;
    k->place = 0;
    k->scope = NULL;
    k->func = NULL;
    k->limit = s->buf_end - start > JS_SKIM_MAX_TEXT ? start + JS_SKIM_MAX_TEXT : s->buf_end;
    skim_open_function(k, &f, func_type == JS_PARSE_FUNC_ARROW);
    f.new_target_allowed = fd->new_target_allowed;
    f.super_allowed = fd->super_allowed;
    f.super_call_allowed = fd->super_call_allowed;
    f.arguments_allowed = fd->arguments_allowed;
    k->cover = k->reread = false;
    r = fd->func_type == JS_PARSE_FUNC_CLASS_CONSTRUCTOR ? skim_ref(s, k, JS_ATOM_class_fields_init) : 0;
    if (params && r == 0) {
        fd->in_function_body = false;
        r = js_parse_seek_token(s, params) || skim_params(s, k, &f, func_type) || next_token(s) ? -1 : 0;
        fd->in_function_body = true;
        if (r == 0 && s->token.val == TOK_ARROW)
            r = next_token(s) ? -1 : 0;
        if (r == 0)
            r = s->token.val != '{' || next_token(s) ? -1 : 0;
    }
    for (i = 0; i < fd->arg_count && r == 0 && !params; i++)
        r = skim_declare_var(s, k, fd->args[i].var_name);
    if (r == 0)
        r = skim_body(s, k);
    if (k->cover)
        r = -1;
    if (r == 0) {
        if (skim_close_function(k, &f, fd->is_func_expr ? fd->func_name : JS_ATOM_NULL))
            fd->need_home_object = true;
        for (i = 0; i < k->ref_count; i++)
            if (js_tdz_add_name(ctx, fd, k->name[SKIM_REF_NAME(k->ref[i])].atom, fd->scope_level, false, (k->ref[i] & SKIM_REF_ASSIGNED) != 0))
                return -1;
#ifdef QJS_LATE_CHECK
        if (k->found)
            skim_check_inner(s, fd, k->found);
#endif
        return 1;
    }
    JS_LATE_ASSERT(!k->found || js_memory_failed(ctx));
    /* The bodies that were open cannot be skimmed either. If this one was too long, that is only likely, and only for those that are long already. */
    k->refused_count = 0;
    for (i = 0; i < min_int(k->level, countof(k->body)); i++) {
        if (s->token.ptr <= k->limit || k->limit - k->body[i] > JS_SKIM_MAX_TEXT / 4)
            k->refused[k->refused_count++] = k->body[i];
    }
    if (k->rec_count > 0 && !k->found && !js_memory_failed(ctx)) {
        js_free_skim_inner(ctx->rt, k->old);
        k->old = js_skim_copy_records(s, NULL, k->rec, 0, k->rec_count, 0, k->rec_name_count, 0);
    }
    /* the names have no bindings between two skims */
    for (i = 0; i < k->lex_count; i++)
        k->name[k->lex[i].name].lex = -1;
    for (i = 0; i < k->var_count; i++)
        k->name[k->var[i].name].var = -1;
    fd->is_strict_mode = strict;
    fd->has_use_strict = had_strict;
    fd->func_kind = func_kind;
    fd->func_type = func_type;
    fd->in_function_body = true;
    fd->need_home_object = false;
    if (js_memory_failed(ctx) || JS_IsUncatchableError(ctx->rt->current_exception))
        return -1;
    JS_FreeValue(ctx, JS_GetException(ctx));
    return js_parse_seek_token(s, &pos) ? -1 : 0;
}
