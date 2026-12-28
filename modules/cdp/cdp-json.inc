/* JSON, as the protocol needs it. Part of quickjs-cdp.c. */

static bool grow(void *list, int n, size_t size) {
  void **p = list, *q;

  /* n is a power of two (or 0) each time the list is full */
  if (n != 0 && (n & (n - 1)) != 0) return true;
  if ((size_t)n > SIZE_MAX / 2 / size) return false;
  q = realloc(*p, size * (n ? (size_t)n * 2 : 1));
  if (!q) return false;
  *p = q;
  return true;
}

static char *copy_string(const char *s) {
  const size_t n = strlen(s) + 1;
  char *p = malloc(n);
  if (p) memcpy(p, s, n);
  return p;
}

/* ---------------------------------------------------------------- JSON --- */

typedef enum {
  J_NULL,
  J_FALSE,
  J_TRUE,
  J_RAW, /* a number, or any other text that is JSON already */
  J_STRING,
  J_ARRAY,
  J_OBJECT
} JsonKind;

/* One value. Without memory there is none (NULL), which every function below
   takes: the property is missing from the message then. */
typedef struct Json {
  JsonKind kind;
  char *key;  /* its name in the object it is in */
  char *text; /* J_RAW and J_STRING: UTF-8, a lone surrogate in three bytes */
  size_t len;
  struct Json *first, *last, *next;
} Json;

static Json *json_new(JsonKind kind) {
  Json *j = calloc(1, sizeof(*j));
  if (j) j->kind = kind;
  return j;
}

static Json *json_text(JsonKind kind, const char *s, size_t len) {
  Json *j = json_new(kind);
  if (!j) return NULL;
  j->text = malloc(len + 1);
  if (!j->text) {
    free(j);
    return NULL;
  }
  memcpy(j->text, s, len);
  j->text[len] = '\0';
  j->len = len;
  return j;
}

static Json *json_object(void) { return json_new(J_OBJECT); }
static Json *json_array(void) { return json_new(J_ARRAY); }
static Json *json_string(const char *s) {
  return json_text(J_STRING, s ? s : "", s ? strlen(s) : 0);
}

static void json_free(Json *j) {
  while (j) {
    Json *next = j->next;
    json_free(j->first);
    free(j->key);
    free(j->text);
    free(j);
    j = next;
  }
}

/* Takes ownership of v. */
static void json_push(Json *list, Json *v) {
  if (!v) return;
  if (!list) {
    json_free(v);
    return;
  }
  if (list->last)
    list->last->next = v;
  else
    list->first = v;
  list->last = v;
}

/* Takes ownership of v. A name is set once. */
static void json_set(Json *o, const char *k, Json *v) {
  if (!v) return;
  v->key = copy_string(k);
  if (!v->key) {
    json_free(v);
    return;
  }
  json_push(o, v);
}

static void json_set_string(Json *o, const char *k, const char *v) {
  json_set(o, k, json_string(v));
}

static void json_set_int(Json *o, const char *k, int64_t v) {
  char buf[24];
  snprintf(buf, sizeof(buf), "%lld", (long long)v);
  json_set(o, k, json_text(J_RAW, buf, strlen(buf)));
}

static void json_set_bool(Json *o, const char *k, bool v) {
  json_set(o, k, json_new(v ? J_TRUE : J_FALSE));
}

/* An id is a string in the protocol. */
static void json_set_id(Json *o, const char *k, int id) {
  char buf[16];
  snprintf(buf, sizeof(buf), "%d", id);
  json_set_string(o, k, buf);
}

/* Borrowed. NULL when there is no such property. */
static const Json *json_get(const Json *o, const char *k) {
  if (!o || o->kind != J_OBJECT) return NULL;
  for (const Json *j = o->first; j; j = j->next)
    if (strcmp(j->key, k) == 0) return j;
  return NULL;
}

/* Borrowed. NULL when the property is absent or no string. */
static const char *json_get_string(const Json *o, const char *k) {
  const Json *j = json_get(o, k);
  return j && j->kind == J_STRING ? j->text : NULL;
}

static int json_get_int(const Json *o, const char *k, int fallback) {
  const Json *j = json_get(o, k);
  if (!j || j->kind != J_RAW) return fallback;
  const double d = strtod(j->text, NULL);
  return d >= INT32_MIN && d <= INT32_MAX ? (int)d : fallback;
}

static bool json_get_bool(const Json *o, const char *k, bool fallback) {
  const Json *j = json_get(o, k);
  if (!j || (j->kind != J_TRUE && j->kind != J_FALSE)) return fallback;
  return j->kind == J_TRUE;
}

static void json_write_string(DynBuf *b, const char *s, size_t len) {
  const uint8_t *p = (const uint8_t *)s, *end = p + len;

  dbuf_putc(b, '"');
  while (p < end) {
    const uint8_t c = *p;
    if (c == '"' || c == '\\') {
      dbuf_putc(b, '\\');
      dbuf_putc(b, c);
    } else if (c < 0x20) {
      dbuf_printf(b, "\\u%04x", c);
    } else if (c == 0xed && end - p >= 3 && p[1] >= 0xa0) {
      /* half of a surrogate pair, which UTF-8 has no form of */
      dbuf_printf(
          b, "\\u%04x", 0xd000 | (unsigned)(p[1] & 0x3f) << 6 | (p[2] & 0x3f));
      p += 2;
    } else {
      dbuf_putc(b, c);
    }
    p++;
  }
  dbuf_putc(b, '"');
}

static void json_write(DynBuf *b, const Json *j) {
  switch (j->kind) {
    case J_NULL: dbuf_putstr(b, "null"); break;
    case J_FALSE: dbuf_putstr(b, "false"); break;
    case J_TRUE: dbuf_putstr(b, "true"); break;
    case J_RAW: dbuf_put(b, j->text, j->len); break;
    case J_STRING: json_write_string(b, j->text, j->len); break;
    case J_ARRAY:
    case J_OBJECT:
      dbuf_putc(b, j->kind == J_ARRAY ? '[' : '{');
      for (const Json *c = j->first; c; c = c->next) {
        if (c != j->first) dbuf_putc(b, ',');
        if (j->kind == J_OBJECT) {
          json_write_string(b, c->key, strlen(c->key));
          dbuf_putc(b, ':');
        }
        json_write(b, c);
      }
      dbuf_putc(b, j->kind == J_ARRAY ? ']' : '}');
      break;
  }
}

/* The text of a value, to be freed with free(). NULL without memory. */
static char *json_print(const Json *j, size_t *plen) {
  DynBuf b;

  if (!j) return NULL;
  dbuf_init(&b);
  json_write(&b, j);
  dbuf_putc(&b, '\0');
  if (dbuf_error(&b)) {
    dbuf_free(&b);
    return NULL;
  }
  if (plen) *plen = b.size - 1;
  return (char *)b.buf;
}

typedef struct {
  const char *p, *end;
  int depth;
} JsonReader;

static void json_space(JsonReader *r) {
  while (r->p < r->end &&
         (*r->p == ' ' || *r->p == '\t' || *r->p == '\n' || *r->p == '\r'))
    r->p++;
}

/* The four digits behind a \u, or -1. */
static int json_hex4(JsonReader *r) {
  int v = 0;
  if (r->end - r->p < 4) return -1;
  for (int i = 0; i < 4; i++) {
    const char c = *r->p++;
    if (c >= '0' && c <= '9')
      v = v * 16 + c - '0';
    else if ((c | 32) >= 'a' && (c | 32) <= 'f')
      v = v * 16 + (c | 32) - 'a' + 10;
    else
      return -1;
  }
  return v;
}

static void put_utf8(DynBuf *b, unsigned c) {
  if (c < 0x80) {
    dbuf_putc(b, (uint8_t)c);
  } else if (c < 0x800) {
    dbuf_putc(b, (uint8_t)(0xc0 | c >> 6));
    dbuf_putc(b, (uint8_t)(0x80 | (c & 0x3f)));
  } else if (c < 0x10000) {
    dbuf_putc(b, (uint8_t)(0xe0 | c >> 12));
    dbuf_putc(b, (uint8_t)(0x80 | (c >> 6 & 0x3f)));
    dbuf_putc(b, (uint8_t)(0x80 | (c & 0x3f)));
  } else {
    dbuf_putc(b, (uint8_t)(0xf0 | c >> 18));
    dbuf_putc(b, (uint8_t)(0x80 | (c >> 12 & 0x3f)));
    dbuf_putc(b, (uint8_t)(0x80 | (c >> 6 & 0x3f)));
    dbuf_putc(b, (uint8_t)(0x80 | (c & 0x3f)));
  }
}

/* At the opening quote. */
static Json *json_read_string(JsonReader *r) {
  DynBuf b;
  Json *j = NULL;

  dbuf_init(&b);
  r->p++;
  while (r->p < r->end && *r->p != '"') {
    char c = *r->p++;
    if ((uint8_t)c < 0x20) goto done;
    if (c != '\\') {
      dbuf_putc(&b, (uint8_t)c);
      continue;
    }
    if (r->p == r->end) goto done;
    switch (c = *r->p++) {
      case 'b': dbuf_putc(&b, '\b'); break;
      case 'f': dbuf_putc(&b, '\f'); break;
      case 'n': dbuf_putc(&b, '\n'); break;
      case 'r': dbuf_putc(&b, '\r'); break;
      case 't': dbuf_putc(&b, '\t'); break;
      case '"':
      case '\\':
      case '/': dbuf_putc(&b, (uint8_t)c); break;
      case 'u': {
        int v = json_hex4(r);
        if (v < 0) goto done;
        if (v >= 0xd800 && v < 0xdc00 && r->end - r->p >= 6 &&
            r->p[0] == '\\' && r->p[1] == 'u') {
          const char *back = r->p;
          r->p += 2;
          const int low = json_hex4(r);
          if (low >= 0xdc00 && low < 0xe000)
            v = 0x10000 + ((v & 0x3ff) << 10) + (low & 0x3ff);
          else
            r->p = back; /* no pair: it is read again by itself */
        }
        put_utf8(&b, (unsigned)v);
        break;
      }
      default: goto done;
    }
  }
  if (r->p < r->end && !dbuf_error(&b)) {
    r->p++;
    j = json_text(J_STRING, b.buf ? (char *)b.buf : "", b.size);
  }
done:
  dbuf_free(&b);
  return j;
}

/* NULL: this is not JSON, or there is no memory. */
static Json *json_read(JsonReader *r) {
  json_space(r);
  if (r->p == r->end) return NULL;

  const char c = *r->p;
  if (c == '"') return json_read_string(r);
  if (c == '{' || c == '[') {
    const char close = c == '{' ? '}' : ']';
    Json *j = r->depth < 256 ? json_new(c == '{' ? J_OBJECT : J_ARRAY) : NULL;
    if (!j) return NULL;
    r->depth++;
    r->p++;
    json_space(r);
    if (r->p < r->end && *r->p == close) {
      r->p++;
      r->depth--;
      return j;
    }
    for (;;) {
      Json *key = NULL, *v;
      if (c == '{') {
        json_space(r);
        if (r->p == r->end || *r->p != '"' || !(key = json_read_string(r)))
          break;
        json_space(r);
        if (r->p == r->end || *r->p != ':') {
          json_free(key);
          break;
        }
        r->p++;
      }
      v = json_read(r);
      if (v && key) {
        v->key = key->text;
        key->text = NULL;
      }
      json_free(key);
      if (!v) break;
      json_push(j, v);
      json_space(r);
      if (r->p == r->end) break;
      const char sep = *r->p++;
      if (sep == close) {
        r->depth--;
        return j;
      }
      if (sep != ',') break;
    }
    json_free(j);
    return NULL;
  }
  if (c == '-' || (c >= '0' && c <= '9')) {
    const char *start = r->p;
    while (r->p < r->end && strchr("+-.eE0123456789", *r->p) && *r->p) r->p++;
    return json_text(J_RAW, start, (size_t)(r->p - start));
  }
  static const struct {
    const char *name;
    JsonKind kind;
  } words[] = {{"null", J_NULL}, {"true", J_TRUE}, {"false", J_FALSE}};
  for (size_t i = 0; i < countof(words); i++) {
    const size_t n = strlen(words[i].name);
    if ((size_t)(r->end - r->p) >= n && memcmp(r->p, words[i].name, n) == 0) {
      r->p += n;
      return json_new(words[i].kind);
    }
  }
  return NULL;
}

static Json *json_parse(const char *text, size_t len) {
  JsonReader r = {text, text + len, 0};
  Json *j = json_read(&r);
  json_space(&r);
  if (j && r.p != r.end) {
    json_free(j);
    j = NULL;
  }
  return j;
}

static Json *json_copy(const Json *j) {
  size_t len = 0;
  char *text = json_print(j, &len);
  Json *copy = text ? json_parse(text, len) : NULL;
  free(text);
  return copy;
}

/* Takes a property away and frees it. */
static void json_remove(Json *o, const char *k) {
  Json *prev = NULL;
  if (!o || o->kind != J_OBJECT) return;
  for (Json *j = o->first; j; prev = j, j = j->next) {
    if (strcmp(j->key, k) != 0) continue;
    if (prev)
      prev->next = j->next;
    else
      o->first = j->next;
    if (o->last == j) o->last = prev;
    j->next = NULL;
    json_free(j);
    return;
  }
}

/* json_set() for a name that may be there. */
static void json_put(Json *o, const char *k, Json *v) {
  json_remove(o, k);
  json_set(o, k, v);
}

static void json_set_double(Json *o, const char *k, double v) {
  char buf[40];
  if (isfinite(v) && v == trunc(v) && fabs(v) < 1e15) {
    json_set_int(o, k, (int64_t)v);
    return;
  }
  snprintf(buf, sizeof(buf), "%.17g", isfinite(v) ? v : 0);
  json_set(o, k, json_text(J_RAW, buf, strlen(buf)));
}

static double json_get_double(const Json *o, const char *k, double fallback) {
  const Json *j = json_get(o, k);
  return j && j->kind == J_RAW ? strtod(j->text, NULL) : fallback;
}

static bool json_is_true(const Json *o, const char *k) {
  return json_get_bool(o, k, false);
}

static const char *json_text_of(const Json *j) {
  return j && j->kind == J_STRING ? j->text : "";
}

static char *text_format(const char *fmt, ...) {
  va_list ap;
  int n;
  char *p;
  va_start(ap, fmt);
  n = vsnprintf(NULL, 0, fmt, ap);
  va_end(ap);
  if (n < 0 || !(p = malloc((size_t)n + 1))) return NULL;
  va_start(ap, fmt);
  vsnprintf(p, (size_t)n + 1, fmt, ap);
  va_end(ap);
  return p;
}
