/* What the frontend is shown of a value of the program: remote objects,
   previews, properties. Part of quickjs-cdp.c.

   Describing a value runs as little of the program as can be: getters of the
   engine, and nothing of a proxy. What an error inherits is read as the program
   would, and its formatters run. The program can be ended there: then nothing
   more of it runs, see is_ending(). */

enum {
  MAX_VALUES = 10000000,
  MAX_DEEP_ARRAY = 10000000,
  MAX_CHARACTERS = (1 << 29) - 24,
  MAX_DEPTH = 1000
};

typedef enum { WRAP_ID, WRAP_JSON, WRAP_PREVIEW, WRAP_DEEP } WrapMode;

typedef struct {
  WrapMode mode;
  int max_depth;          /* WRAP_DEEP */
  const Json *parameters; /* WRAP_DEEP, borrowed */
} WrapOptions;

/* What the agent made itself, to be shown in its own way. */
typedef enum {
  KIND_NONE,
  KIND_ENTRY,
  KIND_SCOPE,
  KIND_SCOPE_LIST,
  KIND_ENTRY_LIST,
  KIND_LOCATION,
  KIND_PRIVATE_METHOD,
  KIND_PRIVATE_METHODS
} InternalKind;

static void drop_exception(JSContext *ctx) {
  JS_FreeValue(ctx, JS_GetException(ctx));
}

/* The program was told to end, and the end has not been reported yet. */
static bool is_ending(const QJSCDPAgent *agent) {
  return agent->cut_short || agent->terminating || agent->timed_out;
}

/* A function of the agent that saw the end hands it on to the program. */
static JSValue throw_ending(JSContext *ctx) {
  if (JS_HasException(ctx)) drop_exception(ctx);
  JS_ThrowInternalError(ctx, "interrupted");
  JSValue e = JS_GetException(ctx);
  JS_SetUncatchableError(ctx, e);
  return JS_Throw(ctx, e);
}

static Json *exception_text(QJSCDPAgent *agent, JSContext *ctx, JSValueConst exception);

static void mark_kind(
    QJSCDPAgent *agent, JSContext *ctx, JSValueConst obj, InternalKind kind) {
  JSAtom key = JS_ValueToAtom(ctx, agent->kind_key);
  if (JS_DefinePropertyValue(ctx, obj, key, JS_NewInt32(ctx, kind), 0) < 0)
    drop_exception(ctx);
  JS_FreeAtom(ctx, key);
}

static InternalKind kind_of(
    QJSCDPAgent *agent, JSContext *ctx, JSValueConst v) {
  JSPropertyDescriptor d;
  InternalKind kind = KIND_NONE;
  if (!JS_IsObject(v) || JS_IsProxy(v)) return KIND_NONE;
  JSAtom key = JS_ValueToAtom(ctx, agent->kind_key);
  const int r = JS_GetOwnProperty(ctx, &d, v, key);
  JS_FreeAtom(ctx, key);
  if (r < 0) drop_exception(ctx);
  if (r > 0) {
    int32_t n = 0;
    JS_ToInt32(ctx, &n, d.value);
    kind = (InternalKind)n;
    JS_FreeValue(ctx, d.value);
    JS_FreeValue(ctx, d.getter);
    JS_FreeValue(ctx, d.setter);
  }
  return kind;
}

/* The characters of a string, or NULL. An exception is dropped. */
static Json *text_of(JSContext *ctx, JSValueConst v) {
  size_t len = 0;
  const char *s = JS_ToCStringLen(ctx, &len, v);
  Json *j = NULL;
  if (s) {
    j = json_text(J_STRING, s, len);
    JS_FreeCString(ctx, s);
  } else {
    drop_exception(ctx);
  }
  return j;
}

static Json *text_of_free(JSContext *ctx, JSValue v) {
  Json *j = NULL;
  if (JS_IsException(v))
    drop_exception(ctx);
  else
    j = text_of(ctx, v);
  JS_FreeValue(ctx, v);
  return j;
}

/* How many UTF-16 units the text has, and where the unit `n` starts. */
static size_t units_of(const char *s, size_t len) {
  size_t n = 0;
  for (size_t i = 0; i < len; i++) {
    const uint8_t c = (uint8_t)s[i];
    if ((c & 0xc0) != 0x80) n += c >= 0xf0 ? 2 : 1;
  }
  return n;
}

static size_t unit_offset(const char *s, size_t len, size_t n) {
  size_t i = 0;
  for (; i < len && n > 0;) {
    const uint8_t c = (uint8_t)s[i];
    const size_t units = c >= 0xf0 ? 2 : 1;
    n = n > units ? n - units : 0;
    i += c >= 0xf0 ? 4 : c >= 0xe0 ? 3 : c >= 0xc0 ? 2 : 1;
  }
  return i < len ? i : len;
}

/* At most 100 characters: the middle or the end is left out. Takes `j`. */
static Json *shorten(Json *j, bool middle) {
  if (!j) return NULL;
  const size_t units = units_of(j->text, j->len);
  if (units <= 100) return j;
  const size_t head = unit_offset(j->text, j->len, middle ? 50 : 99);
  const size_t tail =
      middle ? unit_offset(j->text, j->len, units - 49) : j->len;
  char *p = malloc(head + 3 + (j->len - tail) + 1);
  if (!p) return j;
  memcpy(p, j->text, head);
  memcpy(p + head, "\xe2\x80\xa6", 3);
  memcpy(p + head + 3, j->text + tail, j->len - tail);
  const size_t len = head + 3 + (j->len - tail);
  p[len] = '\0';
  free(j->text);
  j->text = p;
  j->len = len;
  return j;
}

/* A number as the program would print it; `*special`: JSON has no form of it. */
static Json *number_text(JSContext *ctx, JSValueConst v, bool *special) {
  double d = 0;
  JS_ToFloat64(ctx, &d, v);
  *special = true;
  if (isnan(d)) return json_string("NaN");
  if (isinf(d)) return json_string(d > 0 ? "Infinity" : "-Infinity");
  if (d == 0 && signbit(d)) return json_string("-0");
  *special = false;
  return text_of(ctx, v);
}

/* At most 1000 characters. */
static Json *class_name(JSContext *ctx, JSValueConst v) {
  Json *j = text_of_free(ctx, JS_GetDebugClassName(ctx, v));
  if (j && units_of(j->text, j->len) > 1000) {
    const size_t at = unit_offset(j->text, j->len, 1000);
    char *text = text_format("%.*s\xe2\x80\xa6", (int)at, j->text);
    json_free(j);
    j = json_string(text);
    free(text);
  }
  return j;
}

/* A property the object has itself, read without running the program: undefined
   for an accessor of the program's. `builtin`: run one of the engine's. */
static JSValue plain_property(
    JSContext *ctx, JSValueConst obj, const char *name, bool builtin) {
  JSPropertyDescriptor d;
  JSValue v = JS_UNDEFINED;
  JSAtom atom = JS_NewAtom(ctx, name);
  const int r = JS_GetOwnProperty(ctx, &d, obj, atom);
  if (r < 0) {
    drop_exception(ctx);
  } else if (r > 0) {
    if (d.flags & JS_PROP_GETSET) {
      if (builtin && JS_IsDebugBuiltin(d.getter)) {
        v = JS_GetProperty(ctx, obj, atom);
        if (JS_IsException(v)) {
          drop_exception(ctx);
          v = JS_UNDEFINED;
        }
      }
    } else {
      v = JS_DupValue(ctx, d.value);
    }
    JS_FreeValue(ctx, d.value);
    JS_FreeValue(ctx, d.getter);
    JS_FreeValue(ctx, d.setter);
  }
  JS_FreeAtom(ctx, atom);
  return v;
}

/* The same for one that may be inherited. */
static JSValue builtin_property(
    JSContext *ctx, JSValueConst obj, const char *name) {
  JSValue at = JS_DupValue(ctx, obj);
  JSAtom atom = JS_NewAtom(ctx, name);
  JSValue v = JS_UNDEFINED;
  for (int n = 0; n < 1000 && JS_IsObject(at) && !JS_IsProxy(at); n++) {
    JSPropertyDescriptor d;
    const int r = JS_GetOwnProperty(ctx, &d, at, atom);
    if (r < 0) drop_exception(ctx);
    if (r > 0) {
      if (!(d.flags & JS_PROP_GETSET))
        v = JS_DupValue(ctx, d.value);
      else if (JS_IsDebugBuiltin(d.getter)) {
        v = JS_GetProperty(ctx, obj, atom);
        if (JS_IsException(v)) {
          drop_exception(ctx);
          v = JS_UNDEFINED;
        }
      }
      JS_FreeValue(ctx, d.value);
      JS_FreeValue(ctx, d.getter);
      JS_FreeValue(ctx, d.setter);
      break;
    }
    JSValue up = JS_GetPrototype(ctx, at);
    JS_FreeValue(ctx, at);
    at = up;
    if (JS_IsException(at)) {
      drop_exception(ctx);
      at = JS_UNDEFINED;
    }
  }
  JS_FreeAtom(ctx, atom);
  JS_FreeValue(ctx, at);
  return v;
}

/* A property of an error. Its own ones as above, inherited ones as the program would read them. */
static JSValue error_property(
    QJSCDPAgent *agent, JSContext *ctx, JSValueConst obj, const char *name) {
  if (is_ending(agent)) return JS_UNDEFINED;
  JSAtom atom = JS_NewAtom(ctx, name);
  const int has = JS_IsProxy(obj) ? 1 : JS_GetOwnProperty(ctx, NULL, obj, atom);
  JSValue v = JS_UNDEFINED;
  if (has < 0) {
    drop_exception(ctx);
  } else if (has > 0) {
    if (!JS_IsProxy(obj)) v = plain_property(ctx, obj, name, !agent->no_effect);
  } else {
    v = JS_GetProperty(ctx, obj, atom);
    if (JS_IsException(v)) {
      drop_exception(ctx);
      v = JS_UNDEFINED;
    }
  }
  JS_FreeAtom(ctx, atom);
  return v;
}

/* "Name: message" and the lines of the stack. */
static Json *error_text(QJSCDPAgent *agent, JSContext *ctx, JSValueConst v) {
  DynBuf b;
  Json *name = NULL, *part, *out;

  JSValue p = error_property(agent, ctx, v, "name");
  if (JS_IsString(p)) {
    name = text_of(ctx, p);
    if (name && (name->len == 0 || strcmp(name->text, "Error") == 0)) {
      json_free(name);
      name = NULL;
    }
  }
  JS_FreeValue(ctx, p);
  if (!name) name = class_name(ctx, v);
  dbuf_init(&b);
  if (name) dbuf_put(&b, name->text, name->len);
  json_free(name);
  p = error_property(agent, ctx, v, "message");
  if (JS_IsString(p) && (part = text_of(ctx, p))) {
    if (part->len) {
      dbuf_putstr(&b, ": ");
      dbuf_put(&b, part->text, part->len);
    }
    json_free(part);
  }
  JS_FreeValue(ctx, p);
  p = error_property(agent, ctx, v, "stack");
  if (JS_IsString(p) && (part = text_of(ctx, p))) {
    const char *at = strncmp(part->text, "    at ", 7) == 0
                         ? part->text
                         : strstr(part->text, "\n    at ");
    if (at) {
      size_t n = strlen(at);
      if (*at != '\n') dbuf_putc(&b, '\n');
      while (n && at[n - 1] == '\n') n--;
      dbuf_put(&b, at, n);
    }
    json_free(part);
  }
  JS_FreeValue(ctx, p);
  out = json_text(J_STRING, (char *)b.buf, b.size);
  dbuf_free(&b);
  return out;
}

/* The same in a message about an exception. It asks the program for nothing: only a property that holds a string counts. */
static Json *error_message(JSContext *ctx, JSValueConst v) {
  JSValue p = builtin_property(ctx, v, "name");
  Json *name = JS_IsString(p) ? text_of(ctx, p) : NULL;
  JS_FreeValue(ctx, p);
  p = builtin_property(ctx, v, "message");
  Json *message = JS_IsString(p) ? text_of(ctx, p) : NULL;
  JS_FreeValue(ctx, p);
  DynBuf b;
  dbuf_init(&b);
  if (name) dbuf_put(&b, name->text, name->len);
  if (name && name->len && message && message->len) dbuf_putstr(&b, ": ");
  if (message) dbuf_put(&b, message->text, message->len);
  json_free(name);
  json_free(message);
  Json *out = json_text(J_STRING, b.buf ? (char *)b.buf : "", b.size);
  dbuf_free(&b);
  return out;
}

static Json *counted_text(JSContext *ctx, JSValueConst v, int64_t n) {
  Json *name = class_name(ctx, v);
  char *text = text_format("%s(%lld)", json_text_of(name), (long long)n);
  Json *j = json_string(text);
  free(text);
  json_free(name);
  return j;
}

static int64_t number_property(
    JSContext *ctx, JSValueConst v, const char *name) {
  int64_t n = 0;
  JSValue p = builtin_property(ctx, v, name);
  if (JS_IsNumber(p)) JS_ToInt64(ctx, &n, p);
  JS_FreeValue(ctx, p);
  return n;
}

static bool is_array_like(JSContext *ctx, JSValueConst v, int64_t *length) {
  if (JS_IsArray(v) && !JS_IsProxy(v)) {
    JS_GetLength(ctx, v, length);
    return true;
  }
  if (JS_GetDebugKind(v) == JS_DEBUG_KIND_ARGUMENTS) {
    JSValue n = plain_property(ctx, v, "length", false);
    const bool ok = JS_IsNumber(n);
    if (ok) JS_ToInt64(ctx, length, n);
    JS_FreeValue(ctx, n);
    return ok && *length >= 0;
  }
  return false;
}

static Json *entry_text(QJSCDPAgent *agent, JSContext *ctx, JSValueConst v);

/* The kind and the text of an object. `*subtype` is a constant, or NULL. */
static Json *describe_object(
    QJSCDPAgent *agent, JSContext *ctx, JSValueConst v, const char **subtype) {
  int64_t n = 0;
  *subtype = NULL;
  if (agent->client.subtype) {
    char *text = NULL;
    const char *own =
        agent->client.subtype(agent->client.opaque, ctx, v, &text);
    if (own) {
      *subtype = own;
      if (text) return json_string(text);
      if (strcmp(own, "error") == 0) return error_text(agent, ctx, v);
      if (strcmp(own, "array") == 0)
        return counted_text(ctx, v, number_property(ctx, v, "length"));
      *subtype = NULL;
      return class_name(ctx, v);
    }
  }
  if (JS_IsProxy(v)) {
    *subtype = "proxy";
    JSValue target = JS_GetProxyTarget(ctx, v);
    Json *out = NULL;
    if (JS_IsException(target)) {
      drop_exception(ctx);
    } else if (JS_IsObject(target)) {
      Json *name = class_name(ctx, target);
      char *text = text_format("Proxy(%s)", json_text_of(name));
      out = json_string(text);
      free(text);
      json_free(name);
    }
    JS_FreeValue(ctx, target);
    return out ? out : json_string("Proxy");
  }
  switch (kind_of(agent, ctx, v)) {
    case KIND_SCOPE_LIST: {
      char *text;
      JS_GetLength(ctx, v, &n);
      *subtype = "internal#scopeList";
      text = text_format("Scopes[%d]", (int)n);
      Json *out = json_string(text);
      free(text);
      return out;
    }
    case KIND_ENTRY: *subtype = "internal#entry"; return entry_text(agent, ctx, v);
    case KIND_PRIVATE_METHODS: {
      char *text;
      JS_GetLength(ctx, v, &n);
      *subtype = "internal#privateMethodList";
      text = text_format("PrivateMethods[%d]", (int)n);
      Json *out = json_string(text);
      free(text);
      return out;
    }
    case KIND_PRIVATE_METHOD: {
      const char *ignored;
      JSValue method = plain_property(ctx, v, "value", false);
      *subtype = "internal#privateMethod";
      Json *out = JS_IsFunction(ctx, method) ? text_of_free(ctx, JS_GetDebugFunctionText(ctx, method))
          : JS_IsObject(method)             ? describe_object(agent, ctx, method, &ignored)
                                            : json_string("");
      JS_FreeValue(ctx, method);
      return out;
    }
    case KIND_SCOPE:
      *subtype = "internal#scope";
      return text_of_free(ctx, plain_property(ctx, v, "description", false));
    default: break;
  }
  if (JS_IsRegExp(v)) {
    *subtype = "regexp";
    return text_of_free(ctx, JS_GetDebugRegExpText(ctx, v));
  }
  if (JS_IsDate(v)) {
    *subtype = "date";
    return text_of_free(ctx, JS_GetDebugDateText(ctx, v));
  }
  if (JS_IsPromise(v)) {
    *subtype = "promise";
    return class_name(ctx, v);
  }
  if (JS_IsError(v)) {
    *subtype = "error";
    return error_text(agent, ctx, v);
  }
  if (JS_IsMap(v) || JS_IsSet(v)) {
    bool pairs;
    *subtype = JS_IsMap(v) ? "map" : "set";
    JSValue list = JS_GetDebugEntries(ctx, v, &pairs);
    if (JS_IsException(list))
      drop_exception(ctx);
    else
      JS_GetLength(ctx, list, &n);
    JS_FreeValue(ctx, list);
    return counted_text(ctx, v, pairs ? n / 2 : n);
  }
  if (JS_IsWeakMap(v) || JS_IsWeakSet(v)) {
    *subtype = JS_IsWeakMap(v) ? "weakmap" : "weakset";
    return class_name(ctx, v);
  }
  if (JS_GetTypedArrayType(v) >= 0) {
    *subtype = "typedarray";
    return counted_text(ctx, v, number_property(ctx, v, "length"));
  }
  JSValue wasm = JS_GetDebugWasmType(ctx, v);
  if (JS_IsString(wasm)) {
    Json *text = text_of(ctx, wasm);
    JS_FreeValue(ctx, wasm);
    *subtype = "wasmvalue";
    return text;
  }
  switch (JS_GetDebugKind(v)) {
    case JS_DEBUG_KIND_COLLECTION_ITERATOR:
      *subtype = "iterator";
      return class_name(ctx, v);
    case JS_DEBUG_KIND_GENERATOR:
      *subtype = "generator";
      return class_name(ctx, v);
    case JS_DEBUG_KIND_ARRAY_BUFFER:
      *subtype = "arraybuffer";
      return counted_text(ctx, v, number_property(ctx, v, "byteLength"));
    case JS_DEBUG_KIND_DATAVIEW:
      *subtype = "dataview";
      return counted_text(ctx, v, number_property(ctx, v, "byteLength"));
    default: break;
  }
  if (is_array_like(ctx, v, &n)) {
    *subtype = "array";
    return counted_text(ctx, v, n);
  }
  Json *name = class_name(ctx, v);
  if (name && strcmp(name->text, "Memory") == 0) {
    JSValue tag = builtin_property(ctx, v, "buffer");
    if (JS_GetDebugKind(tag) == JS_DEBUG_KIND_ARRAY_BUFFER) {
      *subtype = "webassemblymemory";
      n = number_property(ctx, tag, "byteLength") / 65536;
      json_free(name);
      name = counted_text(ctx, v, n);
    }
    JS_FreeValue(ctx, tag);
  }
  return name;
}

static Json *symbol_text(JSContext *ctx, JSValueConst v) {
  JSValue d = JS_GetPropertyStr(ctx, v, "description");
  if (JS_IsException(d)) {
    drop_exception(ctx);
    d = JS_UNDEFINED;
  }
  Json *name = JS_IsString(d) ? text_of(ctx, d) : NULL;
  char *text = text_format("Symbol(%s)", json_text_of(name));
  Json *j = json_string(text);
  free(text);
  json_free(name);
  JS_FreeValue(ctx, d);
  return j;
}

static Json *bigint_text(JSContext *ctx, JSValueConst v) {
  Json *digits = text_of(ctx, v);
  char *text = text_format("%sn", json_text_of(digits));
  Json *j = json_string(text);
  free(text);
  json_free(digits);
  return j;
}

/* The protocol's name for the type of a value. */
static const char *type_name(JSContext *ctx, JSValueConst v) {
  if (JS_IsUndefined(v)) return "undefined";
  if (JS_IsBool(v)) return "boolean";
  if (JS_IsNumber(v)) return "number";
  if (JS_IsString(v)) return "string";
  if (JS_IsBigInt(v)) return "bigint";
  if (JS_IsSymbol(v)) return "symbol";
  if (JS_IsFunction(ctx, v) && !JS_IsProxy(v)) return "function";
  return "object";
}

static bool is_primitive(JSContext *ctx, JSValueConst v) {
  (void)ctx;
  return JS_IsUndefined(v) || JS_IsNull(v) || JS_IsBool(v) || JS_IsString(v);
}

static Json *primitive_text(JSContext *ctx, JSValueConst v) {
  if (JS_IsUndefined(v)) return json_string("undefined");
  if (JS_IsNull(v)) return json_string("null");
  if (JS_IsBool(v)) return json_string(JS_ToBool(ctx, v) ? "true" : "false");
  return text_of(ctx, v);
}

/* ---- values as JSON ---- */

typedef struct {
  int64_t values, characters;
  const char *error; /* the reason, once it failed; "": an exception */
} ValueBudget;

/* A message that is larger than this is of no use to anybody, and can take all the memory. */
#define FULL_BUDGET {MAX_VALUES, MAX_CHARACTERS, NULL}

static bool take(int64_t *left, int64_t n, const char **error) {
  if (n <= *left) {
    *left -= n;
    return true;
  }
  *error = "Object is too large to be returned by value";
  return false;
}

static int64_t string_length(JSContext *ctx, JSValueConst v) {
  int64_t n = 0;
  if (JS_GetLength(ctx, v, &n) < 0) drop_exception(ctx);
  return n;
}

static Json *value_as_json(
    JSContext *ctx, JSValueConst v, int depth, ValueBudget *budget) {
  if (depth <= 0) {
    budget->error = "Object reference chain is too long";
    return NULL;
  }
  if (JS_IsNull(v) || JS_IsUndefined(v)) return json_new(J_NULL);
  if (JS_IsBool(v)) return json_new(JS_ToBool(ctx, v) ? J_TRUE : J_FALSE);
  if (JS_IsNumber(v)) {
    bool special;
    Json *j = number_text(ctx, v, &special);
    if (special) {
      const bool zero = j && strcmp(j->text, "-0") == 0;
      json_free(j);
      return zero ? json_text(J_RAW, "-0", 2) : json_new(J_NULL);
    }
    if (j) j->kind = J_RAW;
    return j;
  }
  if (JS_IsString(v))
    return take(&budget->characters, string_length(ctx, v), &budget->error)
               ? text_of(ctx, v) : NULL;
  if (!JS_IsObject(v)) {
    budget->error = "Object couldn't be returned by value";
    return NULL;
  }
  if (JS_IsArray(v) && !JS_IsProxy(v)) {
    int64_t n = 0;
    JS_GetLength(ctx, v, &n);
    if (n > MAX_DEEP_ARRAY) {
      budget->error = "Array length exceeds maximum limit";
      return NULL;
    }
    if (!take(&budget->values, n, &budget->error)) return NULL;
    Json *list = json_array();
    for (int64_t i = 0; i < n; i++) {
      JSValue e = JS_GetPropertyInt64(ctx, v, i);
      if (JS_IsException(e)) {
        drop_exception(ctx);
        budget->error = "Internal error";
        break;
      }
      json_push(list, value_as_json(ctx, e, depth - 1, budget));
      JS_FreeValue(ctx, e);
      if (budget->error) break;
    }
    return list;
  }
  JSPropertyEnum *names;
  uint32_t n;
  if (JS_GetOwnPropertyNames(
          ctx, &names, &n, v, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) < 0) {
    drop_exception(ctx);
    budget->error = "Internal error";
    return NULL;
  }
  Json *out = json_object();
  take(&budget->values, n, &budget->error);
  for (uint32_t i = 0; i < n && !budget->error; i++) {
    JSValue e = JS_GetProperty(ctx, v, names[i].atom);
    if (JS_IsException(e)) {
      drop_exception(ctx);
      budget->error = "Internal error";
    } else if (!JS_IsUndefined(e)) {
      Json *name = text_of_free(ctx, JS_AtomToString(ctx, names[i].atom));
      json_set(
          out, json_text_of(name), value_as_json(ctx, e, depth - 1, budget));
      json_free(name);
    }
    JS_FreeValue(ctx, e);
  }
  JS_FreePropertyEnum(ctx, names, n);
  return out;
}

/* ---- properties ---- */

/* One property. Values are counted; JS_UNINITIALIZED: there is none. */
typedef struct {
  Json *name;
  JSValue value, getter, setter, symbol;
  bool writable, configurable, enumerable, own, index, thrown;
  bool synthetic; /* an accessor of the engine's, shown with its value */
} Property;

static void free_property(JSContext *ctx, Property *p) {
  json_free(p->name);
  JS_FreeValue(ctx, p->value);
  JS_FreeValue(ctx, p->getter);
  JS_FreeValue(ctx, p->setter);
  JS_FreeValue(ctx, p->symbol);
}

/* Returns false to end the walk. The property goes back to the caller. */
typedef bool PropertyFunc(void *opaque, JSContext *ctx, Property *p);

typedef struct {
  JSAtom *list;
  int n;
} AtomSet;

static bool atom_seen(AtomSet *s, JSAtom a) {
  for (int i = 0; i < s->n; i++)
    if (s->list[i] == a) return true;
  return false;
}

/* A list that the agent makes to be looked at: it has nothing from a prototype. */
static JSValue bare_array(JSContext *ctx) {
  JSValue list = JS_NewArray(ctx);
  if (!JS_IsException(list)) JS_SetPrototype(ctx, list, JS_NULL);
  return list;
}

/* An error of V8 has its `stack` before its `message`. */
static void stack_first(JSContext *ctx, JSPropertyEnum *names, uint32_t n) {
  const JSAtom stack = JS_NewAtom(ctx, "stack"), message = JS_NewAtom(ctx, "message");
  uint32_t at = n;
  for (uint32_t i = 0; i < n; i++) {
    if (names[i].atom == message && at == n) at = i;
    if (names[i].atom == stack && at < i) {
      const JSPropertyEnum e = names[i];
      memmove(names + at + 1, names + at, (i - at) * sizeof(*names));
      names[at] = e;
      break;
    }
  }
  JS_FreeAtom(ctx, stack);
  JS_FreeAtom(ctx, message);
}

/* V8 lists the indices, then the names that are enumerable, then all others. */
static void enumerable_first(JSContext *ctx, JSPropertyEnum *names, uint32_t n) {
  uint32_t at = 0, index;
  while (at < n && atom_is_index(ctx, &index, names[at].atom) && names[at].is_enumerable) at++;
  JSPropertyEnum *rest = malloc((n - at + 1) * sizeof(*rest));
  uint32_t k = 0, out = at;
  if (!rest) return;
  for (uint32_t i = at; i < n; i++) {
    JSValue name = JS_AtomToValue(ctx, names[i].atom);
    if (names[i].is_enumerable && !JS_IsSymbol(name)) names[out++] = names[i];
    else rest[k++] = names[i];
    JS_FreeValue(ctx, name);
  }
  memcpy(names + out, rest, k * sizeof(*rest));
  free(rest);
}

/* The body of a request or of a response is gone once it was read. */
static bool consumes_body(JSContext *ctx, JSValueConst v) {
  static const char *const names[] = {"Request", "Response"};
  JSValue global = JS_GetGlobalObject(ctx);
  bool is = false;
  for (size_t i = 0; i < countof(names) && !is; i++) {
    JSValue c = JS_GetPropertyStr(ctx, global, names[i]);
    if (JS_IsException(c)) {
      drop_exception(ctx);
    } else if (JS_IsObject(c)) {
      const int r = JS_IsInstanceOf(ctx, v, c);
      if (r < 0) drop_exception(ctx);
      is = r > 0;
    }
    JS_FreeValue(ctx, c);
  }
  JS_FreeValue(ctx, global);
  return is;
}

/* False: an exception is pending. */
static bool walk_properties(
    QJSCDPAgent *agent, JSContext *ctx, JSValueConst object, bool own_only,
    bool accessors_only, bool no_index, PropertyFunc *each, void *opaque) {
  AtomSet seen = {0};
  JSValue at = JS_DupValue(ctx, object);
  const InternalKind kind = kind_of(agent, ctx, object);
  bool own = true, ok = true, going = true;

  if (kind == KIND_SCOPE) {
    JS_FreeValue(ctx, at);
    at = plain_property(ctx, object, "object", false);
  }
  JSValue receiver = JS_DupValue(ctx, at);
  while (going && JS_IsObject(at) && !is_ending(agent)) {
    JSPropertyEnum *names = NULL;
    uint32_t n = 0;

    if (JS_IsProxy(at)) break;
    if (JS_GetOwnPropertyNames(
            ctx, &names, &n, at,
            JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK | JS_GPN_SET_ENUM) < 0) {
      ok = false;
      break;
    }
    JSValue inherited = JS_UNDEFINED; /* the stack of an error that has none of its own: V8 gives it to each */
    if (own && JS_IsError(at)) {
      const JSAtom stack = JS_NewAtom(ctx, "stack");
      if (JS_GetOwnProperty(ctx, NULL, at, stack) == 0) {
        inherited = JS_GetProperty(ctx, at, stack);
        if (JS_IsException(inherited)) drop_exception(ctx);
        JSPropertyEnum *more =
            JS_IsString(inherited) ? js_realloc(ctx, names, (n + 1) * sizeof(*names)) : NULL;
        if (more) {
          names = more;
          names[n++] = (JSPropertyEnum){.is_enumerable = false, .atom = JS_DupAtom(ctx, stack)};
        }
      }
      JS_FreeAtom(ctx, stack);
      stack_first(ctx, names, n);
    }
    enumerable_first(ctx, names, n);
    for (uint32_t i = 0; i < n && going; i++) {
      const JSAtom atom = names[i].atom;
      JSPropertyDescriptor d;
      Property p = {0};
      uint32_t index;

      p.index = atom_is_index(ctx, &index, atom);
      if (p.index && no_index) continue;
      if (!own && atom_seen(&seen, atom)) continue;
      if (!own_only && grow(&seen.list, seen.n, sizeof(JSAtom)))
        seen.list[seen.n++] = JS_DupAtom(ctx, atom);
      p.value = p.getter = p.setter = p.symbol = JS_UNINITIALIZED;
      p.own = own;
      JSValue name = JS_AtomToValue(ctx, atom);
      if (JS_IsSymbol(name)) {
        p.name = symbol_text(ctx, name);
        p.symbol = JS_DupValue(ctx, name);
      } else {
        p.name = text_of(ctx, name);
      }
      JS_FreeValue(ctx, name);
      if ((kind == KIND_SCOPE_LIST || kind == KIND_PRIVATE_METHODS) && p.name &&
          strcmp(p.name->text, "length") == 0) {
        free_property(ctx, &p);
        continue;
      }
      const int r = JS_GetOwnProperty(ctx, &d, at, atom);
      if (r < 0) {
        p.value = JS_GetException(ctx);
        p.thrown = true;
      } else if (r == 0 && JS_IsString(inherited) && p.name && strcmp(p.name->text, "stack") == 0) {
        p.writable = p.configurable = true;
        p.value = JS_DupValue(ctx, inherited);
      } else if (r == 0) {
        free_property(ctx, &p);
        continue;
      } else {
        p.enumerable = (d.flags & JS_PROP_ENUMERABLE) != 0;
        p.configurable = (d.flags & JS_PROP_CONFIGURABLE) != 0;
        if (d.flags & JS_PROP_GETSET) {
          const bool is_proto =
              p.name && strcmp(p.name->text, "__proto__") == 0;
          JS_FreeValue(ctx, d.value);
          if (JS_IsDebugUnavailable(d.getter)) {
            JS_FreeValue(ctx, d.getter);
            JS_FreeValue(ctx, d.setter);
            d.getter = d.setter = JS_UNINITIALIZED;
          } else if (!is_proto && JS_IsDebugBuiltin(d.getter) &&
                     !(p.name && strcmp(p.name->text, "body") == 0 && consumes_body(ctx, receiver))) {
            JSValue v = is_ending(agent) ? JS_UNDEFINED : JS_GetProperty(ctx, receiver, atom);
            if (JS_IsException(v)) {
              drop_exception(ctx);
            } else if (JS_IsPromise(v) && JS_PromiseState(ctx, v) == JS_PROMISE_REJECTED) {
              /* the program is not to hear of it */
              JS_PromiseMarkAsHandled(ctx, v);
              JS_FreeValue(ctx, v);
            } else {
              p.value = v;
              p.synthetic = true;
              JS_FreeValue(ctx, d.getter);
              JS_FreeValue(ctx, d.setter);
              d.getter = d.setter = JS_UNINITIALIZED;
            }
          }
          p.getter = d.getter;
          p.setter = d.setter;
        } else {
          p.writable = (d.flags & JS_PROP_WRITABLE) != 0;
          p.value = d.value;
          JS_FreeValue(ctx, d.getter);
          JS_FreeValue(ctx, d.setter);
        }
      }
      if (is_ending(agent)) going = false;
      else if (!accessors_only || p.synthetic || !JS_IsUninitialized(p.getter) ||
               !JS_IsUninitialized(p.setter))
        going = each(opaque, ctx, &p);
      free_property(ctx, &p);
    }
    JS_FreePropertyEnum(ctx, names, n);
    JS_FreeValue(ctx, inherited);
    if (own_only) break;
    JSValue up = JS_GetPrototype(ctx, at);
    JS_FreeValue(ctx, at);
    at = up;
    own = false;
    if (JS_IsException(at)) {
      drop_exception(ctx);
      at = JS_UNDEFINED;
    }
  }
  for (int i = 0; i < seen.n; i++) JS_FreeAtom(ctx, seen.list[i]);
  free(seen.list);
  JS_FreeValue(ctx, at);
  JS_FreeValue(ctx, receiver);
  return ok;
}

/* The internal slots, and what the agent adds to them: name, value ... */
static int int_property(JSContext *ctx, JSValueConst list, int64_t at) {
  int32_t n = 0;
  JSValue v = JS_GetPropertyInt64(ctx, list, at);
  if (JS_ToInt32(ctx, &n, v)) drop_exception(ctx);
  JS_FreeValue(ctx, v);
  return n;
}

static JSValue internal_properties(
    QJSCDPAgent *agent, JSContext *ctx, JSValueConst v) {
  JSValue list = JS_NewArray(ctx), slots, entries;
  uint32_t n = 0;
  int64_t count = 0;
  bool pairs;

#define ADD(name, value)                                                  \
  do {                                                                    \
    JSValue added = (value);                                              \
    if (JS_DefinePropertyValueUint32(                                     \
            ctx, list, n++, JS_NewString(ctx, name), JS_PROP_C_W_E) < 0)  \
      drop_exception(ctx);                                                \
    if (JS_IsException(added)) {                                          \
      drop_exception(ctx);                                                \
      added = JS_UNDEFINED;                                               \
    }                                                                     \
    if (JS_DefinePropertyValueUint32(ctx, list, n++, added, JS_PROP_C_W_E) < 0) \
      drop_exception(ctx);                                                \
  } while (0)

  if (JS_IsException(list)) {
    drop_exception(ctx);
    return JS_UNDEFINED;
  }
  if (kind_of(agent, ctx, v) == KIND_ENTRY) return list;
  uint32_t script;
  int line, col;
  const bool generator = JS_GetDebugKind(v) == JS_DEBUG_KIND_GENERATOR;
  if (JS_GetDebugLocation(ctx, v, &script, &line, &col)) {
    JSValue place = JS_NewObject(ctx);
    char id[16];
    snprintf(id, sizeof(id), "%u", script);
    JS_DefinePropertyValueStr(
        ctx, place, "scriptId", JS_NewString(ctx, id), JS_PROP_C_W_E);
    JS_DefinePropertyValueStr(
        ctx, place, "lineNumber", JS_NewInt32(ctx, line - 1), JS_PROP_C_W_E);
    JS_DefinePropertyValueStr(
        ctx, place, "columnNumber", JS_NewInt32(ctx, col - 1), JS_PROP_C_W_E);
    mark_kind(agent, ctx, place, KIND_LOCATION);
    ADD(generator ? "[[GeneratorLocation]]" : "[[FunctionLocation]]", place);
  }
  if (JS_GetDebugKind(v) == JS_DEBUG_KIND_GENERATOR_FUNCTION)
    ADD("[[IsGenerator]]", JS_TRUE);
  slots = JS_GetDebugInternals(ctx, v);
  if (JS_IsException(slots)) {
    drop_exception(ctx);
  } else {
    JS_GetLength(ctx, slots, &count);
    for (int64_t i = 0; i < count; i++)
      if (JS_DefinePropertyValueUint32(
              ctx, list, n++, JS_GetPropertyInt64(ctx, slots, i),
              JS_PROP_C_W_E) < 0)
        drop_exception(ctx);
  }
  JS_FreeValue(ctx, slots);
  entries = JS_GetDebugEntries(ctx, v, &pairs);
  if (JS_IsArray(entries)) {
    JSValue wrapped = bare_array(ctx);
    uint32_t k = 0;
    count = 0;
    JS_GetLength(ctx, entries, &count);
    for (int64_t i = 0; i < count; i += pairs ? 2 : 1) {
      JSValue e = JS_NewObjectProto(ctx, JS_NULL);
      if (pairs)
        JS_DefinePropertyValueStr(
            ctx, e, "key", JS_GetPropertyInt64(ctx, entries, i),
            JS_PROP_C_W_E);
      JS_DefinePropertyValueStr(
          ctx, e, "value", JS_GetPropertyInt64(ctx, entries, i + pairs),
          JS_PROP_C_W_E);
      mark_kind(agent, ctx, e, KIND_ENTRY);
      JS_DefinePropertyValueUint32(ctx, wrapped, k++, e, JS_PROP_C_W_E);
    }
    mark_kind(agent, ctx, wrapped, KIND_ENTRY_LIST);
    ADD("[[Entries]]", wrapped);
  } else if (JS_IsException(entries)) {
    drop_exception(ctx);
  }
  JS_FreeValue(ctx, entries);
  if ((JS_IsFunction(ctx, v) && !JS_IsProxy(v)) || generator) {
    JSValue scopes = scopes_of(agent, ctx, v);
    if (JS_IsUndefined(scopes) && JS_IsDebugBuiltin(v)) {
      scopes = bare_array(ctx);
      if (!JS_IsException(scopes)) mark_kind(agent, ctx, scopes, KIND_SCOPE_LIST);
    }
    if (!JS_IsUndefined(scopes)) ADD("[[Scopes]]", scopes);
  }
  JSValue methods = JS_UNDEFINED, members = JS_GetDebugPrivates(ctx, v);
  uint32_t nmethods = 0;
  count = 0;
  if (JS_IsArray(members)) JS_GetLength(ctx, members, &count);
  if (JS_IsException(members)) drop_exception(ctx);
  for (int64_t i = 0; i < count; i += 4) {
    if (int_property(ctx, members, i + 1) != 1) continue;
    if (nmethods == 0) {
      methods = bare_array(ctx);
      if (JS_IsException(methods)) {
        drop_exception(ctx);
        methods = JS_UNDEFINED;
        break;
      }
    }
    JSValue e = JS_NewObjectProto(ctx, JS_NULL);
    JS_DefinePropertyValueStr(
        ctx, e, "name", JS_GetPropertyInt64(ctx, members, i), JS_PROP_C_W_E);
    JS_DefinePropertyValueStr(
        ctx, e, "value", JS_GetPropertyInt64(ctx, members, i + 2),
        JS_PROP_C_W_E);
    mark_kind(agent, ctx, e, KIND_PRIVATE_METHOD);
    JS_DefinePropertyValueUint32(ctx, methods, nmethods++, e, JS_PROP_C_W_E);
  }
  JS_FreeValue(ctx, members);
  if (!JS_IsUndefined(methods)) {
    mark_kind(agent, ctx, methods, KIND_PRIVATE_METHODS);
    ADD("[[PrivateMethods]]", methods);
  }
#undef ADD
  return list;
}

/* ---- previews ---- */

static Json *object_preview(
    QJSCDPAgent *agent, JSContext *ctx, JSValueConst v, bool entry, bool table,
    int *names, int *indices);

/* A value as a key or a value of a collection. */
static Json *entry_preview(
    QJSCDPAgent *agent, JSContext *ctx, JSValueConst v, int *names,
    int *indices) {
  const char *type = type_name(ctx, v);
  bool special;
  if (JS_IsObject(v) && strcmp(type, "object") == 0)
    return object_preview(agent, ctx, v, true, false, names, indices);
  Json *p = json_object();
  json_set_string(p, "type", type);
  if (JS_IsNull(v)) json_set_string(p, "subtype", "null");
  Json *text;
  if (JS_IsNumber(v))
    text = number_text(ctx, v, &special);
  else if (JS_IsBigInt(v))
    text = shorten(bigint_text(ctx, v), true);
  else if (JS_IsSymbol(v))
    text = symbol_text(ctx, v);
  else if (JS_IsObject(v))
    text = text_of_free(ctx, JS_GetDebugFunctionText(ctx, v));
  else
    text = primitive_text(ctx, v);
  json_set(p, "description", text);
  json_set_bool(p, "overflow", false);
  json_set(p, "properties", json_array());
  return p;
}

static Json *entry_text(QJSCDPAgent *agent, JSContext *ctx, JSValueConst v) {
  Json *part[2] = {NULL, NULL};
  static const char *const names[2] = {"key", "value"};

  /* the frontend can make an entry hold itself, or build long chains of them */
  int n = 0;
  for (const Described *d = agent->described; d; d = d->up, n++)
    if (d->object == JS_VALUE_GET_PTR(v) || n >= 100) return class_name(ctx, v);
  Described self = {agent->described, JS_VALUE_GET_PTR(v)};
  agent->described = &self;
  for (int i = 0; i < 2; i++) {
    JSAtom atom = JS_NewAtom(ctx, names[i]);
    JSPropertyDescriptor d;
    const int r = JS_GetOwnProperty(ctx, &d, v, atom);
    JS_FreeAtom(ctx, atom);
    if (r < 0) drop_exception(ctx);
    if (r <= 0) continue;
    int limit = 5;
    Json *p = entry_preview(agent, ctx, d.value, &limit, &limit);
    const Json *text = json_get(p, "description");
    char *s = text_format(
        JS_IsString(d.value) ? "\"%s\"" : "%s", json_text_of(text));
    part[i] = json_string(s);
    free(s);
    json_free(p);
    JS_FreeValue(ctx, d.value);
    JS_FreeValue(ctx, d.getter);
    JS_FreeValue(ctx, d.setter);
  }
  agent->described = self.up;
  Json *out;
  if (part[0] && part[0]->len) {
    char *s =
        text_format("{%s => %s}", part[0]->text, json_text_of(part[1]));
    out = json_string(s);
    free(s);
    json_free(part[1]);
  } else {
    out = part[1] ? part[1] : json_string("");
  }
  json_free(part[0]);
  return out;
}

static Json *property_preview(
    QJSCDPAgent *agent, JSContext *ctx, const char *name, JSValueConst v) {
  Json *p = json_object(), *text;
  const char *type = type_name(ctx, v), *subtype = NULL;
  bool special;

  json_set_string(p, "name", name);
  json_set_string(p, "type", type);
  if (JS_IsNumber(v)) {
    text = number_text(ctx, v, &special);
  } else if (JS_IsBigInt(v)) {
    text = shorten(bigint_text(ctx, v), true);
  } else if (JS_IsSymbol(v)) {
    text = shorten(symbol_text(ctx, v), false);
  } else if (JS_IsNull(v)) {
    subtype = "null";
    text = json_string("null");
  } else if (!JS_IsObject(v)) {
    text = shorten(primitive_text(ctx, v), true);
  } else if (strcmp(type, "function") == 0) {
    text = json_string("");
  } else {
    text = describe_object(agent, ctx, v, &subtype);
    text = shorten(text, subtype && strcmp(subtype, "regexp") == 0);
  }
  if (kind_of(agent, ctx, v) == KIND_LOCATION) {
    json_free(text);
    json_free(p);
    return NULL;
  }
  json_set(p, "value", text);
  if (subtype) json_set_string(p, "subtype", subtype);
  return p;
}

typedef struct {
  QJSCDPAgent *agent;
  Json *list;
  int *names, *indices;
  int skip;
  bool overflow, table, no_length, buffer;
} PreviewWalk;

static bool preview_property(void *opaque, JSContext *ctx, Property *p) {
  PreviewWalk *w = opaque;
  const char *name = json_text_of(p->name);
  int *limit;

  if (is_ending(w->agent)) return false;
  if (p->thrown) return true;
  if (JS_IsUninitialized(p->value) && !JS_IsFunction(ctx, p->getter))
    return true;
  if (!p->own && !p->synthetic) return true;
  if (strcmp(name, "constructor") == 0 ||
      (w->no_length && strcmp(name, "length") == 0))
    return true;
  if (p->index && w->skip > 0 && --w->skip > 0) return true;
  limit = p->index ? w->indices : w->names;
  if (*limit == 0) {
    w->overflow = true;
    return false;
  }
  --*limit;
  Json *j;
  if (!JS_IsUninitialized(p->value)) {
    j = property_preview(w->agent, ctx, name, p->value);
    if (w->table && JS_IsObject(p->value) && !JS_IsFunction(ctx, p->value)) {
      int n = 1000;
      json_set(
          j, "valuePreview",
          object_preview(w->agent, ctx, p->value, false, false, &n, &n));
    }
  } else {
    j = json_object();
    json_set_string(j, "name", name);
    json_set_string(j, "type", "accessor");
  }
  json_push(w->list, j);
  return true;
}

/* Is this internal slot shown in a preview of such an object? */
static bool slot_in_preview(JSContext *ctx, JSValueConst v, const char *name) {
  (void)ctx;
  switch (JS_GetDebugKind(v)) {
    case JS_DEBUG_KIND_WRAPPER:
    case JS_DEBUG_KIND_STRING_OBJECT:
      return strcmp(name, "[[PrimitiveValue]]") == 0;
    case JS_DEBUG_KIND_GENERATOR:
      return strcmp(name, "[[GeneratorState]]") == 0;
    default: break;
  }
  if (JS_IsPromise(v))
    return strcmp(name, "[[PromiseState]]") == 0 ||
           strcmp(name, "[[PromiseResult]]") == 0;
  if (JS_IsWeakRef(v)) return strcmp(name, "[[WeakRefTarget]]") == 0;
  return false;
}

static Json *object_preview(
    QJSCDPAgent *agent, JSContext *ctx, JSValueConst v, bool entry, bool table,
    int *names, int *indices) {
  const char *subtype;
  Json *text = describe_object(agent, ctx, v, &subtype);
  Json *list = json_array(), *entries = NULL;
  PreviewWalk w = {agent, list, names, indices, 0, false, table, false, false};
  JSValue at = JS_DupValue(ctx, v);
  int64_t n = 0;

  for (int k = 0; k < 1000 && JS_IsProxy(at); k++) {
    JSValue target = JS_GetProxyTarget(ctx, at);
    JS_FreeValue(ctx, at);
    at = target;
    if (JS_IsException(at)) {
      drop_exception(ctx);
      at = JS_UNDEFINED;
    }
  }
  if (JS_IsObject(at) && !JS_IsProxy(at)) {
    JSValue slots = internal_properties(agent, ctx, at);
    for (int part = 0; part < 2; part++) {
      if (part == 1) {
        JS_FreeValue(ctx, slots);
        slots = JS_GetDebugPrivates(ctx, at);
      }
      n = 0;
      if (JS_IsArray(slots)) JS_GetLength(ctx, slots, &n);
      for (int64_t i = 0; i < n; i += part ? 4 : 2) {
        const int kind = part ? int_property(ctx, slots, i + 1) : 0;
        if (kind == 1) continue; /* a method */
        Json *name = text_of_free(ctx, JS_GetPropertyInt64(ctx, slots, i));
        if (part == 1 || slot_in_preview(ctx, at, json_text_of(name))) {
          if (*names == 0) {
            w.overflow = true;
            i = n;
          } else {
            --*names;
            JSValue e = JS_GetPropertyInt64(ctx, slots, i + (part ? 2 : 1));
            if (kind == 2) {
              Json *d = json_object();
              json_set_string(d, "name", json_text_of(name));
              json_set_string(d, "type", "accessor");
              json_push(list, d);
            } else {
              json_push(
                  list, property_preview(agent, ctx, json_text_of(name), e));
            }
            JS_FreeValue(ctx, e);
          }
        }
        json_free(name);
      }
    }
    JS_FreeValue(ctx, slots);
    w.no_length = is_array_like(ctx, at, &n) ||
                  JS_GetDebugKind(at) == JS_DEBUG_KIND_STRING_OBJECT ||
                  (subtype && strcmp(subtype, "array") == 0);
    w.skip = -1;
    if (JS_GetDebugKind(at) == JS_DEBUG_KIND_STRING_OBJECT) {
      n = number_property(ctx, at, "length");
      w.skip = (int)n + 1;
    }
    if (!walk_properties(
            agent, ctx, at, false, false, false, preview_property, &w))
      drop_exception(ctx);

    bool pairs;
    JSValue all = JS_GetDebugEntries(ctx, at, &pairs);
    n = 0;
    if (JS_IsArray(all)) JS_GetLength(ctx, all, &n);
    if (JS_IsException(all)) drop_exception(ctx);
    if (n > 0) {
      if (entry) {
        w.overflow = true;
      } else {
        entries = json_array();
        int count = 0;
        for (int64_t i = 0; i < n; i += pairs ? 2 : 1) {
          if (is_ending(agent)) break;
          if (count++ == 5) {
            w.overflow = true;
            break;
          }
          JSValue key = JS_GetPropertyInt64(ctx, all, i);
          JSValue value = pairs ? JS_GetPropertyInt64(ctx, all, i + 1)
                                : JS_DupValue(ctx, key);
          Json *e = json_object();
          Json *shown = entry_preview(agent, ctx, value, names, indices);
          if (pairs)
            json_set(
                e, "key", entry_preview(agent, ctx, key, names, indices));
          json_set(e, "value", shown);
          json_push(entries, e);
          JS_FreeValue(ctx, key);
          JS_FreeValue(ctx, value);
        }
      }
    }
    JS_FreeValue(ctx, all);
  }
  JS_FreeValue(ctx, at);
  Json *p = json_object();
  json_set_string(p, "type", "object");
  if (subtype) json_set_string(p, "subtype", subtype);
  json_set(p, "description", text);
  json_set_bool(p, "overflow", w.overflow);
  json_set(p, "properties", list);
  if (entries) json_set(p, "entries", entries);
  return p;
}

/* ---- deep serialization ---- */

#define DEEP_THROW "exception during deep serialization"

typedef struct {
  JSValueConst *seen;
  Json **where;
  int n, next_id, level;
  ValueBudget budget;
} DeepState;

static Json *deep_value(
    QJSCDPAgent *agent, JSContext *ctx, JSValueConst v, int depth,
    DeepState *s);

/* The value has been described already: `out` names that place. */
static bool deep_seen(DeepState *s, JSContext *ctx, JSValueConst v, Json *out) {
  for (int i = 0; i < s->n; i++) {
    if (!JS_IsStrictEqual(ctx, s->seen[i], v)) continue;
    Json *first = s->where[i];
    int id = json_get_int(first, "weakLocalObjectReference", 0);
    if (id == 0) {
      id = ++s->next_id;
      json_set_int(first, "weakLocalObjectReference", id);
    }
    json_set(out, "type", json_copy(json_get(first, "type")));
    json_set_int(out, "weakLocalObjectReference", id);
    return true;
  }
  if (s->n % 64 == 0) {
    void *a = realloc(s->seen, sizeof(*s->seen) * (size_t)(s->n + 64));
    if (a) s->seen = a;
    void *b = realloc(s->where, sizeof(*s->where) * (size_t)(s->n + 64));
    if (b) s->where = b;
    if (!a || !b) return true;
  }
  s->seen[s->n] = v;
  s->where[s->n++] = out;
  return false;
}

/* The same for what is inside of a value. */
static Json *deep_inner(
    QJSCDPAgent *agent, JSContext *ctx, JSValueConst v, int depth,
    DeepState *s) {
  if (s->level >= MAX_DEPTH || is_ending(agent)) {
    s->budget.error = DEEP_THROW;
    return json_object();
  }
  s->level++;
  Json *j = deep_value(agent, ctx, v, depth, s);
  s->level--;
  return j;
}

static Json *deep_value(
    QJSCDPAgent *agent, JSContext *ctx, JSValueConst v, int depth,
    DeepState *s) {
  Json *out = json_object();
  const char **error = &s->budget.error;
  bool special;

  if (*error) return out;
  if (JS_IsNull(v)) {
    json_set_string(out, "type", "null");
  } else if (!JS_IsObject(v)) {
    if (JS_IsSymbol(v) && deep_seen(s, ctx, v, out)) return out;
    json_set_string(out, "type", type_name(ctx, v));
    if (JS_IsNumber(v)) {
      Json *n = number_text(ctx, v, &special);
      if (n && !special) n->kind = J_RAW;
      json_set(out, "value", n);
    } else if (JS_IsBool(v)) {
      json_set_bool(out, "value", JS_ToBool(ctx, v));
    } else if (JS_IsBigInt(v)) {
      Json *digits = text_of(ctx, v);
      if (digits && take(&s->budget.characters, (int64_t)digits->len, error)) json_set(out, "value", digits);
      else json_free(digits);
    } else if (JS_IsString(v) && take(&s->budget.characters, string_length(ctx, v), error)) {
      json_set(out, "value", text_of(ctx, v));
    }
  } else {
    const char *subtype = NULL;
    const char *type = "object";
    int64_t n = 0;

    if (deep_seen(s, ctx, v, out)) return out;
    json_free(describe_object(agent, ctx, v, &subtype));
    if (JS_IsFunction(ctx, v) && !JS_IsProxy(v))
      type = "function";
    else if (subtype)
      type = subtype;
    if (strcmp(type, "arraybuffer") == 0 || strcmp(type, "dataview") == 0 ||
        strcmp(type, "webassemblymemory") == 0)
      type = strcmp(type, "arraybuffer") == 0 ? "arraybuffer" : "object";
    json_set_string(out, "type", type);
    if (strcmp(type, "array") == 0) {
      if (depth > 0) {
        Json *list = json_array();
        JS_GetLength(ctx, v, &n);
        if (n > MAX_DEEP_ARRAY)
          *error = "Array length exceeds maximum limit for deep serialization";
        else
          take(&s->budget.values, n, error);
        for (int64_t i = 0; i < n && !*error; i++) {
          JSValue e = JS_GetPropertyInt64(ctx, v, i);
          if (JS_IsException(e)) {
            drop_exception(ctx);
            *error = DEEP_THROW;
            break;
          }
          json_push(list, deep_inner(agent, ctx, e, depth - 1, s));
          JS_FreeValue(ctx, e);
        }
        json_set(out, "value", list);
      }
    } else if (strcmp(type, "date") == 0) {
      json_set(out, "value", text_of_free(ctx, JS_GetDebugDateISO(ctx, v)));
    } else if (strcmp(type, "regexp") == 0) {
      Json *r = json_object(), *all = text_of_free(ctx, JS_GetDebugRegExpText(ctx, v));
      const char *end = all ? strrchr(all->text, '/') : NULL;
      if (end) {
        const size_t len = (size_t)(end - all->text) - 1;
        if (take(&s->budget.characters, (int64_t)units_of(all->text + 1, len), error))
          json_set(r, "pattern", json_text(J_STRING, all->text + 1, len));
        if (end[1]) json_set_string(r, "flags", end + 1);
      }
      json_free(all);
      json_set(out, "value", r);
    } else if (strcmp(type, "map") == 0 || strcmp(type, "set") == 0) {
      bool pairs;
      JSValue all = JS_GetDebugEntries(ctx, v, &pairs);
      if (depth > 0) {
        Json *list = json_array();
        JS_GetLength(ctx, all, &n);
        take(&s->budget.values, n, error);
        for (int64_t i = 0; i < n && !*error; i += pairs ? 2 : 1) {
          JSValue key = JS_GetPropertyInt64(ctx, all, i);
          if (pairs) {
            JSValue e = JS_GetPropertyInt64(ctx, all, i + 1);
            Json *pair = json_array();
            json_push(
                pair, JS_IsString(key)
                          ? (take(&s->budget.characters, string_length(ctx, key), error) ? text_of(ctx, key) : NULL)
                          : deep_inner(agent, ctx, key, depth - 1, s));
            json_push(pair, deep_inner(agent, ctx, e, depth - 1, s));
            json_push(list, pair);
            JS_FreeValue(ctx, e);
          } else {
            json_push(list, deep_inner(agent, ctx, key, depth - 1, s));
          }
          JS_FreeValue(ctx, key);
        }
        json_set(out, "value", list);
      }
      JS_FreeValue(ctx, all);
    } else if (strcmp(type, "object") == 0) {
      if (depth > 0) {
        Json *list = json_array();
        JSPropertyEnum *names = NULL;
        uint32_t count = 0;
        if (JS_GetOwnPropertyNames(
                ctx, &names, &count, v, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) < 0) {
          drop_exception(ctx);
          *error = DEEP_THROW;
        } else {
          take(&s->budget.values, count, error);
        }
        for (uint32_t i = 0; i < count && !*error; i++) {
          JSValue name = JS_AtomToString(ctx, names[i].atom);
          JSValue e = JS_UNDEFINED;
          if (take(&s->budget.characters, string_length(ctx, name), error)) {
            e = JS_GetProperty(ctx, v, names[i].atom);
            if (JS_IsException(e)) {
              drop_exception(ctx);
              *error = DEEP_THROW;
            }
          }
          if (!*error) {
            Json *pair = json_array();
            json_push(pair, text_of(ctx, name));
            json_push(pair, deep_inner(agent, ctx, e, depth - 1, s));
            json_push(list, pair);
            JS_FreeValue(ctx, e);
          }
          JS_FreeValue(ctx, name);
        }
        if (names) JS_FreePropertyEnum(ctx, names, count);
        json_set(out, "value", list);
      }
    }
  }
  return out;
}

/* ---- remote objects ---- */

/* Gives the value an id under which the frontend can ask for it. */
static void bind_object(
    Session *s, JSContext *ctx, Json *out, JSValueConst v, const char *group) {
  Context *c = context_of(s->agent, ctx);
  char *copy = group && *group ? copy_string(group) : NULL;

  if (!c || s->dead || !grow(&s->objs, s->nobjs, sizeof(Object))) {
    free(copy);
    return;
  }
  Object *o = &s->objs[s->nobjs++];
  o->id = ++s->next_obj;
  o->context = c->id;
  o->ctx = JS_DupContext(ctx);
  o->value = JS_DupValue(ctx, v);
  o->group = copy;
  char id[64];
  if (s->shared)
    snprintf(id, sizeof(id), "%d", o->id);
  else
    snprintf(id, sizeof(id), "%lld.%d.%d", id_prefix(s), c->id,
             o->id);
  json_set_string(out, "objectId", id);
}

/* What the program's formatters may make for one value, with all that is nested in it. */
typedef struct {
  int64_t values, characters;
  bool exhausted;
} CustomBudget;
#define CUSTOM_BUDGET {100000, MAX_DEEP_ARRAY, false}

static void custom_preview(
    Session *s, JSContext *ctx, Json *out, JSValueConst v, const char *group,
    JSValueConst config, int depth, CustomBudget *budget);

#define ENDED "Execution was terminated"

/* The remote object of a value. NULL: `*error` says why. `budget`: the value is part of what a formatter returned, which had `config` for it. */
static Json *wrap_nested(
    Session *s, JSContext *ctx, JSValueConst v, const char *group,
    const WrapOptions *opt, JSValueConst config, int custom_depth,
    CustomBudget *budget, const char **error) {
  QJSCDPAgent *agent = s->agent;
  const char *type = type_name(ctx, v), *subtype = NULL;
  Json *o = json_object();
  bool special, bind = JS_IsObject(v) || JS_IsSymbol(v);

  *error = NULL;
  json_set_string(o, "type", type);
  if (kind_of(agent, ctx, v) == KIND_LOCATION) {
    ValueBudget b = FULL_BUDGET;
    json_set_string(o, "subtype", "internal#location");
    json_set_string(o, "description", "Object");
    json_set(o, "value", value_as_json(ctx, v, 10, &b));
    return o;
  }
  if (JS_IsNumber(v)) {
    Json *text = number_text(ctx, v, &special), *shown = json_copy(text);
    if (opt->mode == WRAP_DEEP) {
      json_free(text);
    } else if (special) {
      json_set(o, "unserializableValue", text);
    } else {
      if (text) text->kind = J_RAW;
      json_set(o, "value", text);
    }
    json_set(o, "description", shown);
  } else if (JS_IsBigInt(v)) {
    Json *text = bigint_text(ctx, v);
    if (opt->mode != WRAP_DEEP)
      json_set(o, "unserializableValue", json_copy(text));
    json_set(o, "description", shorten(text, true));
  } else if (JS_IsSymbol(v)) {
    if (opt->mode == WRAP_JSON) {
      json_free(o);
      *error = "Object couldn't be returned by value";
      return NULL;
    }
    json_set(o, "description", symbol_text(ctx, v));
  } else if (is_primitive(ctx, v)) {
    if (JS_IsNull(v)) json_set_string(o, "subtype", "null");
    if (opt->mode != WRAP_DEEP && !JS_IsUndefined(v)) {
      ValueBudget b = FULL_BUDGET;
      json_set(o, "value", value_as_json(ctx, v, 10, &b));
    }
  } else if (opt->mode == WRAP_JSON) {
    ValueBudget b = FULL_BUDGET;
    /* V8 asks for the description, which this answer does not have, too: where nothing may change that can be what ends it */
    if (agent->no_effect && strcmp(type, "function") != 0) json_free(describe_object(agent, ctx, v, &subtype));
    Json *j = value_as_json(ctx, v, MAX_DEPTH, &b);
    if (b.error) {
      json_free(j);
      json_free(o);
      *error = b.error;
      return NULL;
    }
    json_set(o, "value", j);
    bind = false;
  } else if (strcmp(type, "function") == 0) {
    json_set(o, "className", class_name(ctx, v));
    json_set(
        o, "description", text_of_free(ctx, JS_GetDebugFunctionText(ctx, v)));
  } else {
    Json *text = describe_object(agent, ctx, v, &subtype);
    if (subtype) json_set_string(o, "subtype", subtype);
    json_set(o, "className", class_name(ctx, v));
    json_set(o, "description", text);
    if (opt->mode == WRAP_PREVIEW) {
      int names = 5, indices = 100;
      json_set(
          o, "preview",
          object_preview(agent, ctx, v, false, false, &names, &indices));
    }
  }
  if (is_ending(agent)) {
    json_free(o);
    *error = ENDED;
    return NULL;
  }
  if (budget) {
    static const char *const texts[] = {"className", "description", "unserializableValue"};
    int64_t n = 0;
    for (size_t i = 0; i < countof(texts); i++) {
      const Json *text = json_get(o, texts[i]);
      if (text) n += (int64_t)units_of(text->text, text->len);
    }
    if (n > budget->characters) {
      budget->characters = 0;
      budget->exhausted = true;
      json_free(o);
      *error = "Internal error";
      return NULL;
    }
    budget->characters -= n;
  }
  if (s->custom_formatters && JS_IsObject(v) && (opt->mode == WRAP_PREVIEW || budget)) {
    custom_preview(s, ctx, o, v, group, config, custom_depth, budget);
    if (is_ending(agent) || (budget && budget->exhausted)) {
      *error = is_ending(agent) ? ENDED : "Internal error";
      json_free(o);
      return NULL;
    }
  }
  if (opt->mode == WRAP_DEEP) {
    DeepState d = {NULL, NULL, 0, 0, 0, FULL_BUDGET};
    json_set(
        o, "deepSerializedValue",
        deep_value(agent, ctx, v, opt->max_depth, &d));
    free(d.seen);
    free(d.where);
    if (d.budget.error) {
      *error = d.budget.error;
      json_free(o);
      return NULL;
    }
  }
  /* last: what is given up keeps no object */
  if (bind) bind_object(s, ctx, o, v, group);
  return o;
}

static Json *wrap_with(
    Session *s, JSContext *ctx, JSValueConst v, const char *group,
    const WrapOptions *opt, const char **error) {
  return wrap_nested(s, ctx, v, group, opt, JS_UNDEFINED, 20, NULL, error);
}

static Json *wrap(
    Session *s, JSContext *ctx, JSValueConst v, const char *group,
    WrapMode mode) {
  const WrapOptions opt = {mode, 0, NULL};
  const char *error;
  return wrap_with(s, ctx, v, group, &opt, &error);
}

/* The value of console.table(). `columns`: undefined, or an array. */
static Json *wrap_table(
    Session *s, JSContext *ctx, JSValueConst v, JSValueConst columns) {
  int limit = 1000;
  if (JS_IsFunction(ctx, v) && !JS_IsProxy(v)) { /* it has no rows, its text is shown */
    Json *text = json_object();
    json_set_string(text, "type", "string");
    json_set(text, "value", text_of_free(ctx, JS_GetDebugFunctionText(ctx, v)));
    return text;
  }
  Json *o = wrap(s, ctx, v, "console", WRAP_ID);
  if (!o || !JS_IsObject(v)) return o;
  Json *preview =
      object_preview(s->agent, ctx, v, false, true, &limit, &limit);
  int64_t n = 0;
  if (JS_IsArray(columns)) JS_GetLength(ctx, columns, &n);
  Json *wanted = json_array();
  for (int64_t i = 0; i < n && !is_ending(s->agent); i++) {
    JSValue c = JS_GetPropertyInt64(ctx, columns, i);
    if (JS_IsException(c)) {
      drop_exception(ctx);
      break;
    }
    if (JS_IsString(c)) {
      Json *name = text_of(ctx, c);
      bool twice = false;
      for (const Json *k = wanted ? wanted->first : NULL; k; k = k->next)
        twice |= name && strcmp(k->text, name->text) == 0;
      if (twice)
        json_free(name);
      else
        json_push(wanted, name);
    }
    JS_FreeValue(ctx, c);
  }
  if (wanted && wanted->first) {
    const Json *rows = json_get(preview, "properties");
    for (const Json *row = rows ? rows->first : NULL; row; row = row->next) {
      Json *cells = (Json *)json_get(row, "valuePreview");
      const Json *old = json_get(cells, "properties");
      Json *kept = json_array();
      if (!old) {
        json_free(kept);
        continue;
      }
      for (const Json *w = wanted->first; w; w = w->next) {
        const Json *found = NULL;
        for (const Json *c = old->first; c; c = c->next)
          if (strcmp(json_text_of(json_get(c, "name")), w->text) == 0)
            found = c;
        if (found) json_push(kept, json_copy(found));
      }
      json_put(cells, "properties", kept);
    }
  }
  json_free(wanted);
  json_set(o, "preview", preview);
  if (is_ending(s->agent)) {
    json_free(o);
    return NULL;
  }
  return o;
}

/* ---- the program's own formatters (window.devtoolsFormatters) ---- */

enum { CUSTOM_DEPTH = 20 };

typedef struct {
  Session *s;
  const char *group;
  int depth;
  CustomBudget *budget;
} CustomState;

static void report_formatter_error(Session *s, JSContext *ctx, const char *text);

/* Tells the console what went wrong. NULL: the pending exception. A program that is being ended gets no report. */
static void formatter_failed(Session *s, JSContext *ctx, const char *text) {
  Json *own = NULL;
  if (is_ending(s->agent)) return;
  if (!text) {
    JSValue e = JS_GetException(ctx);
    own = exception_text(s->agent, ctx, e);
    JS_FreeValue(ctx, e);
  }
  char *line = text_format("Custom Formatter Failed: Uncaught %s", own ? json_text_of(own) : text ? text : "");
  if (line && units_of(line, strlen(line)) > MAX_CHARACTERS)
    snprintf(line, 64, "Custom Formatter Failed: <message too long>");
  report_formatter_error(s, ctx, line);
  free(line);
  json_free(own);
}

#define TOO_LARGE "JSONML is too large"
#define TOO_DEEP "Too deep hierarchy of inlined custom previews"
#define NO_PROXY "Proxy values are not allowed in JSONML"

static bool charge(int64_t *left, int64_t n, CustomBudget *budget) {
  if (n <= *left) {
    *left -= n;
    return true;
  }
  *left = 0;
  budget->exhausted = true;
  return false;
}

static Json *jsonml_list(CustomState *cs, JSContext *ctx, JSValueConst v, int depth);

/* What a formatter returned, as the frontend gets it. The program's objects stay as they are. NULL: the error was reported. */
static Json *jsonml_value(CustomState *cs, JSContext *ctx, JSValueConst v, int depth) {
  CustomBudget *budget = cs->budget;
  const char *error = NULL;

  if (JS_IsProxy(v)) {
    error = NO_PROXY;
  } else if (JS_IsNull(v) || JS_IsUndefined(v) || JS_IsFunction(ctx, v) || JS_IsSymbol(v)) {
    return json_new(J_NULL);
  } else if (JS_IsBool(v)) {
    return json_new(JS_ToBool(ctx, v) ? J_TRUE : J_FALSE);
  } else if (JS_IsNumber(v)) {
    bool special;
    Json *n = number_text(ctx, v, &special);
    if (special) {
      const bool zero = n && strcmp(n->text, "-0") == 0;
      json_free(n);
      return zero ? json_text(J_RAW, "0", 1) : json_new(J_NULL);
    }
    if (n) n->kind = J_RAW;
    return n;
  } else if (JS_IsString(v)) {
    if (charge(&budget->characters, string_length(ctx, v), budget)) return text_of(ctx, v);
    error = TOO_LARGE;
  } else if (JS_IsArray(v)) {
    return jsonml_list(cs, ctx, v, depth);
  } else if (!JS_IsObject(v)) {
    error = "Cannot serialize value in JSONML";
  } else if (depth <= 0) {
    error = TOO_DEEP;
  } else {
    JSPropertyEnum *names;
    uint32_t n;
    if (JS_GetOwnPropertyNames(ctx, &names, &n, v, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) < 0) {
      formatter_failed(cs->s, ctx, NULL);
      return NULL;
    }
    Json *out = json_object();
    bool ok = charge(&budget->values, n, budget);
    if (!ok) formatter_failed(cs->s, ctx, TOO_LARGE);
    for (uint32_t i = 0; ok && i < n; i++) {
      const int has = JS_GetOwnProperty(ctx, NULL, v, names[i].atom);
      if (has == 0) continue;
      JSValue e = has < 0 ? JS_EXCEPTION : JS_GetProperty(ctx, v, names[i].atom);
      if (JS_IsException(e) || is_ending(cs->s->agent)) {
        formatter_failed(cs->s, ctx, NULL);
        ok = false;
      } else if (!JS_IsUndefined(e) && !JS_IsSymbol(e) && (JS_IsProxy(e) || !JS_IsFunction(ctx, e))) {
        JSValue text = JS_AtomToString(ctx, names[i].atom);
        if (!charge(&budget->characters, string_length(ctx, text), budget)) {
          formatter_failed(cs->s, ctx, TOO_LARGE);
          ok = false;
        } else {
          Json *name = text_of(ctx, text), *shown = jsonml_value(cs, ctx, e, depth - 1);
          if (shown) json_set(out, json_text_of(name), shown);
          else ok = false;
          json_free(name);
        }
        JS_FreeValue(ctx, text);
      }
      JS_FreeValue(ctx, e);
    }
    JS_FreePropertyEnum(ctx, names, n);
    if (ok) return out;
    json_free(out);
    return NULL;
  }
  formatter_failed(cs->s, ctx, error);
  return NULL;
}

/* ["object", {object, config}] stands for the remote object of `object`. Takes nothing. */
static Json *jsonml_object(CustomState *cs, JSContext *ctx, JSValueConst list, int depth) {
  CustomBudget *budget = cs->budget;
  QJSCDPAgent *agent = cs->s->agent;
  const char *error = NULL;
  JSValue attributes, object = JS_UNDEFINED, config = JS_UNDEFINED;
  Json *out = NULL, *shown = NULL;

  if (!charge(&budget->values, 1, budget)) {
    formatter_failed(cs->s, ctx, TOO_LARGE);
    return NULL;
  }
  attributes = JS_GetPropertyInt64(ctx, list, 1);
  if (JS_IsException(attributes)) {
    formatter_failed(cs->s, ctx, NULL);
    return NULL;
  }
  if (!JS_IsObject(attributes)) {
    error = "attributes should be an Object";
  } else if (JS_IsProxy(attributes)) {
    error = NO_PROXY;
  } else {
    object = JS_GetPropertyStr(ctx, attributes, "object");
    if (JS_IsException(object)) goto thrown;
    if (JS_IsUndefined(object)) {
      error = "obligatory attribute \"object\" isn't specified";
    } else if (JS_IsString(object) && !charge(&budget->characters, string_length(ctx, object), budget)) {
      error = TOO_LARGE;
    } else {
      config = JS_GetPropertyStr(ctx, attributes, "config");
      if (JS_IsException(config)) goto thrown;
      if (cs->s->dead || !context_of(agent, ctx)) {
        error = "cannot find context with specified id";
      } else {
        const WrapOptions opt = {WRAP_ID, 0, NULL};
        const char *why;
        shown = wrap_nested(cs->s, ctx, object, cs->group, &opt, config, depth - 1, budget, &why);
        if (is_ending(agent)) goto done;
        if (budget->exhausted) {
          if (!shown) error = TOO_LARGE;
          else goto done;
        } else if (!shown) {
          error = "cannot wrap value";
        }
      }
    }
  }
  if (error) {
    formatter_failed(cs->s, ctx, error);
  } else {
    out = json_array();
    json_push(out, json_string("object"));
    json_push(out, shown);
    shown = NULL;
  }
  goto done;
thrown:
  formatter_failed(cs->s, ctx, NULL);
done:
  json_free(shown);
  JS_FreeValue(ctx, object);
  JS_FreeValue(ctx, config);
  JS_FreeValue(ctx, attributes);
  return out;
}

static Json *jsonml_list(CustomState *cs, JSContext *ctx, JSValueConst v, int depth) {
  CustomBudget *budget = cs->budget;
  int64_t n = 0;

  JS_GetLength(ctx, v, &n);
  if (n == 0) return json_array();
  if (depth <= 0) {
    formatter_failed(cs->s, ctx, TOO_DEEP);
    return NULL;
  }
  JSValue tag = JS_GetPropertyInt64(ctx, v, 0);
  if (!JS_IsString(tag)) {
    formatter_failed(
        cs->s, ctx, JS_IsException(tag) ? NULL : JS_IsProxy(tag) ? NO_PROXY : "tag name must be a string");
    JS_FreeValue(ctx, tag);
    return NULL;
  }
  const int64_t length = string_length(ctx, tag);
  JS_GetLength(ctx, v, &n);
  Json *first = NULL;
  if (length == 6) {
    first = text_of(ctx, tag);
    if (first && strcmp(first->text, "object") == 0) {
      json_free(first);
      JS_FreeValue(ctx, tag);
      if (n == 2) return jsonml_object(cs, ctx, v, depth);
      formatter_failed(cs->s, ctx, "object tag should have 2 elements");
      return NULL;
    }
  }
  /* the elements are counted before any of them is read */
  if (!charge(&budget->values, n > 0 ? n - 1 : 0, budget) || !charge(&budget->characters, length, budget)) {
    formatter_failed(cs->s, ctx, TOO_LARGE);
    json_free(first);
    JS_FreeValue(ctx, tag);
    return NULL;
  }
  Json *out = json_array();
  json_push(out, first ? first : text_of(ctx, tag));
  JS_FreeValue(ctx, tag);
  for (int64_t i = 1; i < n; i++) {
    JSValue e = JS_GetPropertyInt64(ctx, v, i);
    Json *shown = NULL;
    if (JS_IsException(e) || is_ending(cs->s->agent)) formatter_failed(cs->s, ctx, NULL);
    else shown = jsonml_value(cs, ctx, e, depth - 1);
    JS_FreeValue(ctx, e);
    if (!shown) {
      json_free(out);
      return NULL;
    }
    json_push(out, shown);
  }
  return out;
}

/* The text of what a formatter returned. NULL: the error was reported. */
static char *jsonml_text(CustomState *cs, JSContext *ctx, JSValueConst v, size_t *len) {
  const int64_t before = cs->budget->characters;
  Json *tree = jsonml_list(cs, ctx, v, cs->depth);
  if (!tree) return NULL;
  char *text = json_print(tree, len);
  json_free(tree);
  const int64_t charged = before - cs->budget->characters;
  if (!text || ((int64_t)*len > charged && !charge(&cs->budget->characters, (int64_t)*len - charged, cs->budget))) {
    free(text);
    formatter_failed(cs->s, ctx, TOO_LARGE);
    return NULL;
  }
  return text;
}

/* data: [session, object, formatter, config, group] */
static JSValue custom_body(
    JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv,
    int magic, JSValueConst *data) {
  QJSCDPAgent *agent = NULL;
  int32_t id = 0;
  JSValue out = JS_UNDEFINED;
  (void)this_val, (void)argc, (void)argv, (void)magic;
  JS_ToInt32(ctx, &id, data[0]);
  Session *s = session_by_number(ctx, id, &agent);
  if (!s) return JS_NULL;
  enter(agent);
  JSValue f = JS_GetPropertyStr(ctx, data[2], "body"), v = JS_UNDEFINED;
  if (JS_IsException(f)) {
    formatter_failed(s, ctx, NULL);
  } else if (!JS_IsFunction(ctx, f)) {
    formatter_failed(s, ctx, "body should be a Function");
  } else {
    JSValueConst args[2] = {data[1], data[3]};
    v = JS_Call(ctx, f, data[2], 2, args);
    if (JS_IsException(v)) {
      formatter_failed(s, ctx, NULL);
    } else if (JS_IsNull(v)) {
      out = JS_NULL;
    } else if (!JS_IsArray(v) || JS_IsProxy(v)) {
      formatter_failed(s, ctx, "body should return an Array");
    } else {
      Json *group = text_of(ctx, data[4]);
      CustomBudget budget = CUSTOM_BUDGET;
      CustomState cs = {s, json_text_of(group), CUSTOM_DEPTH, &budget};
      size_t len;
      char *text = jsonml_text(&cs, ctx, v, &len);
      if (text) {
        out = JS_ParseJSON(ctx, text, len, "<object>");
        if (JS_IsException(out)) {
          drop_exception(ctx);
          formatter_failed(s, ctx, "cannot serialize body");
          out = JS_UNDEFINED;
        }
      }
      free(text);
      json_free(group);
    }
  }
  JS_FreeValue(ctx, v);
  JS_FreeValue(ctx, f);
  if (is_ending(agent)) {
    JS_FreeValue(ctx, out);
    out = throw_ending(ctx);
  }
  leave(agent);
  return out;
}

static void custom_preview(
    Session *s, JSContext *ctx, Json *out, JSValueConst v, const char *group,
    JSValueConst config, int depth, CustomBudget *budget) {
  QJSCDPAgent *agent = s->agent;
  CustomBudget own = CUSTOM_BUDGET;
  JSValue global = JS_GetGlobalObject(ctx);
  JSValue list = JS_GetPropertyStr(ctx, global, "devtoolsFormatters");
  JSValueConst args[2] = {v, config};
  int64_t n = 0;
  bool going = true;

  JS_FreeValue(ctx, global);
  if (!budget) budget = &own;
  if (JS_IsException(list)) {
    formatter_failed(s, ctx, NULL);
    return;
  }
  if (!JS_IsArray(list) || JS_IsProxy(list)) {
    JS_FreeValue(ctx, list);
    return;
  }
  for (int64_t i = 0; going && !is_ending(agent); i++) {
    JS_GetLength(ctx, list, &n);
    if (i >= n) break;
    JSValue f = JS_GetPropertyInt64(ctx, list, i), header = JS_UNDEFINED;
    JSValue jsonml = JS_UNDEFINED, has = JS_UNDEFINED;
    const char *error = NULL;
    bool thrown = true;
    going = false;
    do {
      if (JS_IsException(f)) break;
      thrown = false;
      if (!JS_IsObject(f)) {
        error = "formatter should be an Object";
        break;
      }
      header = JS_GetPropertyStr(ctx, f, "header");
      if ((thrown = JS_IsException(header))) break;
      if (!JS_IsFunction(ctx, header)) {
        error = "header should be a Function";
        break;
      }
      jsonml = JS_Call(ctx, header, f, 2, args);
      if ((thrown = JS_IsException(jsonml))) break;
      if (!JS_IsArray(jsonml) || JS_IsProxy(jsonml)) {
        going = true;
        break;
      }
      has = JS_GetPropertyStr(ctx, f, "hasBody");
      if ((thrown = JS_IsException(has))) break;
      if (!JS_IsFunction(ctx, has)) {
        going = true;
        break;
      }
      JSValue r = JS_Call(ctx, has, f, 2, args);
      if ((thrown = JS_IsException(r))) break;
      const bool body = JS_ToBool(ctx, r) > 0;
      JS_FreeValue(ctx, r);
      CustomState cs = {s, group, depth, budget};
      size_t len;
      char *text = jsonml_text(&cs, ctx, jsonml, &len);
      if (!text) break;
      Json *p = json_object();
      json_set(p, "header", json_text(J_STRING, text, len));
      free(text);
      if (body) {
        JSValue data[5] = {
            JS_NewInt32(ctx, s->number), JS_DupValue(ctx, v),
            JS_DupValue(ctx, f), JS_DupValue(ctx, config),
            JS_NewString(ctx, group ? group : "")};
        JSValue fn = JS_NewCFunctionData(
            ctx, custom_body, 0, 0, 5, (JSValueConst *)data);
        for (int k = 0; k < 5; k++) JS_FreeValue(ctx, data[k]);
        Json *holder = json_object();
        bind_object(s, ctx, holder, fn, group);
        json_set(
            p, "bodyGetterId", json_copy(json_get(holder, "objectId")));
        json_free(holder);
        JS_FreeValue(ctx, fn);
      }
      json_set(out, "customPreview", p);
    } while (false);
    if (thrown || error) formatter_failed(s, ctx, error);
    JS_FreeValue(ctx, has);
    JS_FreeValue(ctx, jsonml);
    JS_FreeValue(ctx, header);
    JS_FreeValue(ctx, f);
  }
  JS_FreeValue(ctx, list);
}
