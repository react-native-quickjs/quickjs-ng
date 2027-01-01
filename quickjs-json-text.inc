/* JSON.parse of text that json_fast_value cannot read where it is: characters of 16 bits, or bytes without an end mark behind them. Included for
   each of the two, with JSON_CHAR and JSON_NAME. It makes no copy of the text, uses the general parser's key and number readers on short pieces and its
   object building, and gives up as json_fast_value does: -1 for anything it does not expect, and the caller reads the text again. */

static inline const JSON_CHAR *JSON_NAME(ws)(const JSON_CHAR *p, const JSON_CHAR *end)
{
    while (p < end && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t'))
        p++;
    return p;
}

/* The end of a run of characters that a string has as they are; *por gets a bit for every one that some character has. */
static inline const JSON_CHAR *JSON_NAME(run)(const JSON_CHAR *p, const JSON_CHAR *end, uint32_t *por)
{
#if JSON_WIDE
    uint32_t bits = *por;

#ifdef JS_SIMD
    {
        js_u16x8 all = { 0 };

        for (; end - p >= 8; p += 8) {
            js_u16x8 x = js_u16x8_load(p);
            int k = js_u16x8_first((js_u16x8)(x == '"') | (js_u16x8)(x == '\\') | (js_u16x8)(x < 0x20));

            if (k < 8) {
                all |= x & (js_u16x8)((js_u16x8){ 0, 1, 2, 3, 4, 5, 6, 7 } < (uint16_t)k);
                *por = bits | json_any8(all);
                return p + k;
            }
            all |= x;
        }
        bits |= json_any8(all);
    }
#endif
    while (p < end && *p != '"' && *p != '\\' && *p >= 0x20)
        bits |= *p++;
    *por = bits;
    return p;
#else
    return json_scan_plain(p, end, true);
#endif
}

/* A string value, from behind its quote. */
static JSValue JSON_NAME(string)(JSParseState *s, const JSON_CHAR **pp, const JSON_CHAR *end)
{
    JSContext *ctx = s->ctx;
    const JSON_CHAR *p = *pp, *q;
    uint32_t bits = 0;
    StringBuffer b_s, *b = &b_s;

    q = JSON_NAME(run)(p, end, &bits);
    if (q < end && *q == '"') {
#if JSON_WIDE
        size_t n = q - p;

        *pp = q + 1;
        if (unlikely(s->json_saves) && json_shares(s, n) && bits > 0xff)
            return js_sub_string(ctx, s->json_text, p - str16(s->json_text), q - str16(s->json_text));
        if (n == 0)
            return js_empty_string(ctx->rt);
        if (n == 1)
            return js_new_string_char(ctx, *p);
        if (bits <= 0xff) {
            JSString *str;

            if (unlikely(s->json_saves) && n <= JSON_SAME_LEN && ctx->rt->mem.stage >= 2) {
                uint8_t piece[JSON_SAME_LEN];

                json_narrow(piece, p, n);
                return json_short(s, piece, (uint32_t)n);
            }
            str = js_alloc_string(ctx, n, 0);
            if (unlikely(str == NULL))
                return JS_EXCEPTION;
            json_narrow((uint8_t *)&str[1], p, n);
            ((uint8_t *)&str[1])[n] = '\0';
            return JS_MKPTR(JS_TAG_STRING, str);
        }
        return js_new_string16_len(ctx, p, n);
#else
        *pp = q + 1;
        return json_string8(s, p, q);
#endif
    }
    if (string_buffer_init(ctx, b, 48))
        return JS_EXCEPTION;
    for (;;) {
        uint32_t c;
        int i;

        if (q > p) {
#if JSON_WIDE
            if (string_buffer_write16(b, p, q - p))
                goto fail;
#else
            if (string_buffer_write8(b, p, q - p))
                goto fail;
#endif
        }
        if (q >= end)
            goto fail;
        c = *q++;
        if (c == '"')
            break;
        if (c != '\\' || q >= end)
            goto fail;
        c = *q++;
        switch (c) {
        case 'b': c = '\b'; break;
        case 'f': c = '\f'; break;
        case 'n': c = '\n'; break;
        case 'r': c = '\r'; break;
        case 't': c = '\t'; break;
        case '"': case '\\': case '/': break;
        case 'u':
            if (end - q < 4)
                goto fail;
            for (c = 0, i = 0; i < 4; i++) {
                int h = q[i] < 0x80 ? from_hex(q[i]) : -1;

                if (h < 0)
                    goto fail;
                c = c << 4 | (uint32_t)h;
            }
            q += 4;
            break;
        default:
            goto fail;
        }
        if (string_buffer_putc16(b, c))
            goto fail;
        p = q;
        q = JSON_NAME(run)(p, end, &bits);
    }
    *pp = q;
    return string_buffer_end(b);
 fail:
    string_buffer_free(b);
    return JS_EXCEPTION;
}

/* The name of a property, from behind its quote. */
static JSAtom JSON_NAME(key)(JSParseState *s, const JSON_CHAR **pp, const JSON_CHAR *end)
{
    const JSON_CHAR *p = *pp;
    const uint8_t *t = NULL;
    JSValue v;
    JSAtom a;
    size_t n = 0, most = min_int64(end - p, JSON_PIECE - 1);
    uint8_t piece[JSON_PIECE];

    while (n < most && p[n] != '"' && p[n] != '\\' && p[n] >= 0x20 && p[n] < 0x80) {
        piece[n] = (uint8_t)p[n];
        n++;
    }
    if (n < most && p[n] == '"') {
        piece[n] = '"';
        t = piece;
        json_piece(s, piece, n + 1);
        if (json_parse_key_string(s, &t))
            return JS_ATOM_NULL;
        s->token.val = ' ';
        *pp = p + n + 1;
        return s->token.u.ident.atom;
    }
    v = JSON_NAME(string)(s, pp, end);
    if (JS_IsException(v))
        return JS_ATOM_NULL;
    a = JS_ValueToAtom(s->ctx, v);
    JS_FreeValue(s->ctx, v);
    return a;
}

/* Whether the name behind the quote is entry `k` of `c`, a plain one; *pp is then behind its end. */
static inline bool JSON_NAME(is_next)(JSContext *ctx, const JSONShapeCache *c, int k, const JSON_CHAR **pp, const JSON_CHAR *end)
{
    const JSON_CHAR *p = *pp;
    const JSString *ap;
    const uint8_t *a;
    size_t n = 0, len;

#ifdef JS_SIMD
    if (c->plain[k] == 2 && end - p >= 16) {        /* its characters and the quote behind them, compared at once */
        const uint8_t *k16 = c->k16[k];

        n = k16[15];
#if JSON_WIDE
        if (js_u16x8_first((js_u16x8)(js_u16x8_load(p) != js_u16x8_load_bytes(k16))) <= (int)min_int(n, 7) ||
            (n > 7 && js_u16x8_first((js_u16x8)(js_u16x8_load(p + 8) != js_u16x8_load_bytes(k16 + 8))) <= (int)n - 8))
            return false;
#else
        if (js_u8x16_first((js_u8x16)(js_u8x16_load(p) != js_u8x16_load(k16))) <= (int)n)
            return false;
#endif
        *pp = p + n + 1;
        return true;
    }
#endif
    ap = ctx->rt->atom_array[c->atoms[k]];
    a = (const uint8_t *)&ap[1];
    len = ap->len;
    if (len >= (size_t)(end - p) || p[len] != '"')
        return false;
    while (n < len && p[n] == a[n])
        n++;
    if (n < len)
        return false;
    *pp = p + n + 1;
    return true;
}

static int JSON_NAME(number)(JSParseState *s, const JSON_CHAR **pp, const JSON_CHAR *end, JSValue *out)
{
    const JSON_CHAR *p = *pp;
    const uint8_t *t;
    size_t n = 0, most = min_int64(end - p, JSON_PIECE - 1);
    uint8_t piece[JSON_PIECE];

    if (*p != '0' && *p != '-') {
        /* most often a few digits */
        int32_t v = 0;

        for (; n < most && n < 9 && is_digit(p[n]); n++)
            v = v * 10 + (p[n] - '0');
        if (n < most && !is_digit(p[n]) && p[n] != '.' && p[n] != 'e' && p[n] != 'E') {
            *out = js_int32(v);
            *pp = p + n;
            return 0;
        }
        n = 0;
    }
    while (n < most && (is_digit(p[n]) || p[n] == '.' || p[n] == '-' || p[n] == '+' || p[n] == 'e' || p[n] == 'E')) {
        piece[n] = (uint8_t)p[n];
        n++;
    }
    piece[n] = '\0';
    t = piece + (*piece == '-');
    if (n == JSON_PIECE - 1 || !is_digit(*t) || (t[0] == '0' && is_digit(t[1])))
        return -1;
    t = piece;
    json_piece(s, piece, n);
    if (json_parse_number(s, &t) || t != piece + n)
        return -1;
    *out = s->token.u.num.val;
    s->token.val = ' ';
    *pp = p + n;
    return 0;
}

static inline bool JSON_NAME(word)(const JSON_CHAR **pp, const JSON_CHAR *end, const char *word, int n)
{
    const JSON_CHAR *p = *pp;
    int i;

    if (end - p < n)
        return false;
    for (i = 1; i < n; i++)
        if (p[i] != (uint8_t)word[i])
            return false;
    *pp = p + n;
    return true;
}

/* `slot` is the shape-cache slot (json_child_slot). */
static int JSON_NAME(value)(JSParseState *s, const JSON_CHAR **pp, const JSON_CHAR *end, int slot, JSValue *out)
{
    JSContext *ctx = s->ctx;
    const JSON_CHAR *p = *pp;

    if (p >= end || js_check_stack_overflow(ctx->rt, 0))
        return -1;
    switch (*p) {
    case '"':
        p++;
        *out = JSON_NAME(string)(s, &p, end);
        if (JS_IsException(*out))
            return -1;
        *out = js_large_text(ctx, *out);
        break;
    case '-': case '0': case '1': case '2': case '3': case '4':
    case '5': case '6': case '7': case '8': case '9':
        if (JSON_NAME(number)(s, &p, end, out))
            return -1;
        break;
    case 't':
        if (!JSON_NAME(word)(&p, end, "true", 4))
            return -1;
        *out = JS_TRUE;
        break;
    case 'f':
        if (!JSON_NAME(word)(&p, end, "false", 5))
            return -1;
        *out = JS_FALSE;
        break;
    case 'n':
        if (!JSON_NAME(word)(&p, end, "null", 4))
            return -1;
        *out = JS_NULL;
        break;
    case '[':
        {
            JSValue *elems = NULL, *more;
            int size = 0, n = 0, child = json_child_slot(slot, JS_ATOM_NULL);

            p = JSON_NAME(ws)(p + 1, end);
            if (p < end && *p == ']') {
                p++;
            } else {
                for (;;) {
                    if (n >= size) {
                        size = size ? size * 2 : 8;
                        more = js_realloc(ctx, elems, sizeof(JSValue) * size);
                        if (more == NULL)
                            goto no_array;
                        elems = more;
                    }
                    if (JSON_NAME(value)(s, &p, end, child, &elems[n]))
                        goto no_array;
                    n++;
                    p = JSON_NAME(ws)(p, end);
                    if (p >= end || (*p != ',' && *p != ']'))
                        goto no_array;
                    if (*p++ == ']')
                        break;
                    p = JSON_NAME(ws)(p, end);
                }
            }
            *out = js_new_array_from_owned(ctx, n, elems);
            if (JS_IsException(*out))
                return -1;
            break;
        no_array:
            while (n > 0)
                JS_FreeValue(ctx, elems[--n]);
            js_free(ctx, elems);
            return -1;
        }
    case '{':
        {
            JSValue val = json_new_object(ctx, s, slot), v;
            JSONShapeCache *c;
            JSObject *obj;
            JSAtom name;
            int k, matched;
            bool next, held;

            if (JS_IsException(val))
                return -1;
            obj = JS_VALUE_GET_OBJ(val);
            c = json_obj_begin(ctx, s, slot, obj, &matched);
            p = JSON_NAME(ws)(p + 1, end);
            if (p < end && *p == '}') {
                p++;
            } else {
                for (k = 0;; k++) {
                    if (p >= end || *p != '"')
                        goto no_object;
                    p++;
                    next = c && matched && k < c->n && c->plain[k] && c->shapes[k] == JS_SHAPE(obj) && c->shapes[k + 1] != c->shapes[k] &&
                        JSON_NAME(is_next)(ctx, c, k, &p, end);
                    held = !next;
                    if (next) {
                        name = c->atoms[k];
                    } else {
                        name = JSON_NAME(key)(s, &p, end);
                        if (name == JS_ATOM_NULL)
                            goto no_object;
                    }
                    p = JSON_NAME(ws)(p, end);
                    if (p >= end || *p != ':')
                        goto no_value;
                    p = JSON_NAME(ws)(p + 1, end);
                    if (next && p < end && (*p == '{' || *p == '[')) {
                        /* an object in it may make the chain of this one anew */
                        JS_DupAtom(ctx, name);
                        held = true;
                        next = false;
                    }
                    if (JSON_NAME(value)(s, &p, end, json_child_slot(slot, name), &v)) {
                    no_value:
                        if (held)
                            JS_FreeAtom(ctx, name);
                        goto no_object;
                    }
                    if (next) {
                        if (json_obj_adopt_shape(ctx, c, obj, c->shapes[k + 1], v)) {
                            JS_FreeValue(ctx, v);
                            goto no_object;
                        }
                    } else {
                        if (json_obj_add(ctx, s, slot, val, obj, k, &matched, name, v) < 0)
                            goto no_object;
                        c = json_shape_cache_at(ctx, s, slot);
                    }
                    p = JSON_NAME(ws)(p, end);
                    if (p >= end || (*p != ',' && *p != '}'))
                        goto no_object;
                    if (*p++ == '}')
                        break;
                    p = JSON_NAME(ws)(p, end);
                }
            }
            *out = val;
            break;
        no_object:
            JS_FreeValue(ctx, val);
            return -1;
        }
    default:
        return -1;
    }
    *pp = p;
    return 0;
}

#undef JSON_CHAR
#undef JSON_NAME
#undef JSON_WIDE
