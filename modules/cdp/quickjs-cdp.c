/*
 * Copyright (c) Ammar Ahmed.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 *
 * The Chrome DevTools Protocol, for QuickJS. See quickjs-cdp.h.
 *
 * Protocol messages are JSON. They are read into and written from a small tree
 * of C structs, so that handling one neither allocates in nor throws into the
 * heap the debugger exists to observe. Only values of the program itself are
 * made with the engine.
 */

#include "quickjs-cdp.h"

#include "cutils.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct Json Json;

typedef struct {
  int id;
  int context_id;
  char *url;
  char *source;
  /* what a stepping program does not stop in: all of it, or from each odd
     position to the next */
  bool boxed;
  struct Position {
    int line, col;
  } *ranges;
  int nranges;
} Script;

typedef struct {
  int id;
  char *url;
  char *condition;
  int line;
  int col;
  bool resolved;
} Breakpoint;

typedef struct {
  int id;
  JSContext *ctx; /* counted: what is asked of the object later runs there */
  JSValue value;
  char *group;
} RemoteObject;

/* A context the agent speaks for. The embedder owns it. */
typedef struct {
  JSContext *ctx;
  int id;
} Target;

typedef enum {
  MODE_RUN,
  MODE_PAUSE_NEXT,
  MODE_STEP_OVER,
  MODE_STEP_INTO,
  MODE_STEP_OUT
} PauseMode;

/* Where something was started that goes on later: a then(), an await, or a task
   of the embedder's. The next one up is named by its id and may be gone. */
typedef struct {
  uint32_t id, parent;
  const char *what; /* a constant, or `own` */
  char *own;
  Json *frames;
} AsyncStack;
enum { MAX_ASYNC_STACKS = 8192, MAX_ASYNC_FRAMES = 32 };

typedef struct {
  const void *task;
  uint32_t stack;
  bool recurring;
} AsyncTask;

/* A request that waits for a promise. Held by the two functions the promise
   was given, and in the agent's list while that is there. */
typedef struct Waiting {
  struct Waiting *next;
  QJSCDPAgent *agent; /* NULL: answered, or nobody is left to answer */
  JSContext *ctx;     /* not counted: the functions keep it */
  void *session;
  int id;
  char *group;
  bool by_value;
  bool lost; /* the promise is gone and never settled */
} Waiting;

/* On which exceptions the program stops. */
enum { EXC_CAUGHT = 1, EXC_UNCAUGHT = 2 };

struct QJSCDPAgent {
  JSRuntime *rt;
  Target *targets; /* the first is the one meant when a request names none */
  int ntargets;

  QJSCDPSendFunc *send;
  void *send_opaque;

  /* Messages arrive on the inspector thread and are handled on the JS thread.
     The condition variable is what lets the pause loop sleep rather than spin. */
  js_mutex_t lock;
  js_cond_t cond;
  char **queue;
  void **queue_session;
  int queue_len, queue_cap;

  /* What waits for the next message in place of the agent, while paused. */
  QJSCDPWaitFunc *wait;
  void *wait_opaque;

  /* How many calls into the agent are running. qjs_cdp_free() may come from
     inside one of them, through code the frontend evaluates: the agent is
     `dead` from then on, and its memory goes with the last of them. */
  int busy;
  bool dead;

  /* The session whose request is being handled right now. Replies go to it;
     events go to everyone. */
  void *session;

  Script *scripts;
  int nscripts;
  Breakpoint *bps;
  int nbps, next_bp_id;
  RemoteObject *objs;
  int nobjs, next_obj_id;

  bool debugger_enabled;
  bool breakpoints_active;

  PauseMode mode;
  int step_depth;
  int exceptions; /* EXC_* */
  bool paused;
  int quiet; /* > 0: code runs that the frontend does not want to stop in */

  Waiting *waiting;

  int async_depth; /* how many stacks up are shown; 0: none is recorded */
  AsyncStack *stacks; /* MAX_ASYNC_STACKS of them; `id` says which one it is */
  uint32_t next_stack;
  uint32_t *running; /* the stacks of the jobs and tasks that run */
  int nrunning;
  AsyncTask *tasks;
  int ntasks;
  JSValue stack_key; /* the private symbol that a promise's stack is under */

  Json *patterns; /* Debugger.setBlackboxPatterns */
  bool box_anonymous;
  bool boxing; /* is anything in a black box? */
  bool resumed;
  bool skip_all_pauses;
  bool pause_pending; /* under `lock`: any thread may ask for a pause */
};

static void destroy_agent(QJSCDPAgent *agent);

static void enter(QJSCDPAgent *agent) { agent->busy++; }

/* False when the agent is gone with this call. */
static bool leave(QJSCDPAgent *agent) {
  if (--agent->busy == 0 && agent->dead) {
    destroy_agent(agent);
    return false;
  }
  return true;
}

/* Room for one more element behind `n`. False: there is no memory, and nothing
   has changed. */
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

/* ------------------------------------------------------------- sending --- */

/* Takes ownership of msg. */
static void send_message(QJSCDPAgent *agent, Json *msg) {
  size_t len = 0;
  char *text = agent->dead ? NULL : json_print(msg, &len);
  if (text) agent->send(agent->send_opaque, agent->session, text, len);
  free(text);
  json_free(msg);
}

/* Takes ownership of result. */
static void send_result(QJSCDPAgent *agent, int id, Json *result) {
  Json *m = json_object();
  json_set_int(m, "id", id);
  json_set(m, "result", result);
  send_message(agent, m);
}

static void send_empty_result(QJSCDPAgent *agent, int id) {
  send_result(agent, id, json_object());
}

static void send_error_code(
    QJSCDPAgent *agent, int id, int code, const char *message) {
  Json *e = json_object();
  json_set_int(e, "code", code);
  json_set_string(e, "message", message);
  Json *m = json_object();
  json_set_int(m, "id", id);
  json_set(m, "error", e);
  send_message(agent, m);
}

/* -32000 is "server error", which is what the protocol uses for anything the
   engine simply could not do. */
static void send_error(QJSCDPAgent *agent, int id, const char *message) {
  send_error_code(agent, id, -32000, message);
}

/* Takes ownership of params. `everyone` distinguishes something that happened
   in the program, which every attached frontend wants, from a reply-shaped
   event such as the scripts replayed when one frontend enables the debugger --
   which the others have already been told about. */
static void send_event_to(
    QJSCDPAgent *agent, const char *method, Json *params, bool everyone) {
  void *asked = agent->session;
  if (everyone) agent->session = NULL;
  Json *m = json_object();
  json_set_string(m, "method", method);
  json_set(m, "params", params);
  send_message(agent, m);
  agent->session = asked;
}

static void send_event(QJSCDPAgent *agent, const char *method, Json *params) {
  send_event_to(agent, method, params, true);
}

/* ------------------------------------------------------------ contexts --- */

static Target *find_target(QJSCDPAgent *agent, const JSContext *ctx) {
  for (int i = 0; i < agent->ntargets; i++)
    if (agent->targets[i].ctx == ctx) return &agent->targets[i];
  return NULL;
}

/* The context a request names under `key`, or the first one. NULL: there is no
   such context. */
static JSContext *wanted_context(
    QJSCDPAgent *agent, const Json *params, const char *key) {
  if (agent->ntargets == 0) return NULL;
  if (!json_get(params, key)) return agent->targets[0].ctx;
  const int id = json_get_int(params, key, 0);
  for (int i = 0; i < agent->ntargets; i++)
    if (agent->targets[i].id == id) return agent->targets[i].ctx;
  return NULL;
}

static int context_id(QJSCDPAgent *agent, const JSContext *ctx) {
  const Target *t = find_target(agent, ctx);
  return t ? t->id : 0;
}

/* ------------------------------------------------------- remote objects --- */

/* Sets the objectId of `out`. Without memory it has none: the frontend shows
   the object and cannot open it. */
static void remember_object(
    QJSCDPAgent *agent, JSContext *ctx, Json *out, JSValueConst v,
    const char *group) {
  char *copy = group ? copy_string(group) : NULL;

  if (agent->dead || (group && !copy) ||
      !grow(&agent->objs, agent->nobjs, sizeof(RemoteObject))) {
    free(copy);
    return;
  }
  RemoteObject *r = &agent->objs[agent->nobjs++];
  r->id = ++agent->next_obj_id;
  r->ctx = JS_DupContext(ctx);
  r->value = JS_DupValue(ctx, v);
  r->group = copy;
  json_set_id(out, "objectId", r->id);
}

static RemoteObject *find_object(QJSCDPAgent *agent, const char *object_id) {
  if (!object_id) return NULL;
  int id = atoi(object_id);
  for (int i = 0; i < agent->nobjs; i++)
    if (agent->objs[i].id == id) return &agent->objs[i];
  return NULL;
}

/* Freeing the value can run the program's finalizers, so the table is in order
   before. */
static void forget_object(QJSCDPAgent *agent, int i) {
  RemoteObject r = agent->objs[i];
  agent->objs[i] = agent->objs[--agent->nobjs];
  free(r.group);
  JS_FreeValue(r.ctx, r.value);
  JS_FreeContext(r.ctx);
}

static bool release_object(QJSCDPAgent *agent, const char *object_id) {
  RemoteObject *r = find_object(agent, object_id);
  if (!r) return false;
  forget_object(agent, (int)(r - agent->objs));
  return true;
}

static void release_object_group(QJSCDPAgent *agent, const char *group) {
  if (!group) return;
  for (int i = agent->nobjs - 1; i >= 0; i--)
    if (i < agent->nobjs && agent->objs[i].group &&
        strcmp(agent->objs[i].group, group) == 0)
      forget_object(agent, i);
}

static void drop_exception(JSContext *ctx) {
  JS_FreeValue(ctx, JS_GetException(ctx));
}

/* Debuggee -> a JSON string, swallowing any exception a toString() raises. The
   frontend asked for a description, not for the program's error state. */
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

static const char *subtype_name(JSValueConst v) {
  if (JS_IsArray(v)) return "array";
  if (JS_IsError(v)) return "error";
  if (JS_IsDate(v)) return "date";
  if (JS_IsRegExp(v)) return "regexp";
  if (JS_IsMap(v)) return "map";
  if (JS_IsPromise(v)) return "promise";
  if (JS_IsProxy(v)) return "proxy";
  return NULL;
}

/* className comes from the constructor rather than from toString, which for a
   plain object is "[object Object]" and tells the frontend nothing. */
static Json *class_name(JSContext *ctx, JSValueConst v) {
  JSValue ctor = JS_GetPropertyStr(ctx, v, "constructor");
  if (JS_IsException(ctor)) drop_exception(ctx);
  JSValue name =
      JS_IsObject(ctor) ? JS_GetPropertyStr(ctx, ctor, "name") : JS_UNDEFINED;
  if (JS_IsException(name)) drop_exception(ctx);
  Json *j = JS_IsString(name) ? text_of(ctx, name) : NULL;
  JS_FreeValue(ctx, name);
  JS_FreeValue(ctx, ctor);
  if (j && j->len != 0) return j;
  json_free(j);
  return json_string("Object");
}

/* Takes a borrowed debuggee value. */
static Json *to_remote_object(
    QJSCDPAgent *agent, JSContext *ctx, JSValueConst v, const char *group) {
  Json *o = json_object();

  if (JS_IsUndefined(v)) {
    json_set_string(o, "type", "undefined");
  } else if (JS_IsNull(v)) {
    json_set_string(o, "type", "object");
    json_set_string(o, "subtype", "null");
    json_set(o, "value", json_new(J_NULL));
  } else if (JS_IsBool(v)) {
    json_set_string(o, "type", "boolean");
    json_set_bool(o, "value", JS_ToBool(ctx, v));
  } else if (JS_IsNumber(v)) {
    double d = 0;
    JS_ToFloat64(ctx, &d, v);
    json_set_string(o, "type", "number");
    /* NaN, the infinities and -0 have no JSON spelling, so the protocol sends
       them by name instead of as a value. Every other number is just a
       number: adding a description to those would be noise. */
    const char *name = NULL;
    if (isnan(d))
      name = "NaN";
    else if (isinf(d))
      name = d > 0 ? "Infinity" : "-Infinity";
    else if (d == 0 && signbit(d))
      name = "-0";
    if (name) {
      json_set_string(o, "unserializableValue", name);
      json_set_string(o, "description", name);
    } else {
      /* what a program prints for a finite number is JSON */
      Json *n = text_of(ctx, v);
      if (n) n->kind = J_RAW;
      json_set(o, "value", n);
    }
  } else if (JS_IsString(v)) {
    json_set_string(o, "type", "string");
    json_set(o, "value", text_of(ctx, v));
  } else if (JS_IsBigInt(v)) {
    json_set_string(o, "type", "bigint");
    json_set(o, "description", text_of(ctx, v));
  } else if (JS_IsSymbol(v)) {
    JSValue d = JS_GetPropertyStr(ctx, v, "description");
    json_set_string(o, "type", "symbol");
    if (JS_IsException(d)) drop_exception(ctx);
    Json *name = JS_IsString(d) ? text_of(ctx, d) : NULL;
    char text[128];
    snprintf(text, sizeof(text), "Symbol(%.100s)", name ? name->text : "");
    json_set_string(o, "description", text);
    json_free(name);
    JS_FreeValue(ctx, d);
    remember_object(agent, ctx, o, v, group);
  } else {
    const char *sub = subtype_name(v);
    json_set_string(o, "type", JS_IsFunction(ctx, v) ? "function" : "object");
    if (sub) json_set_string(o, "subtype", sub);
    json_set(o, "className", class_name(ctx, v));
    json_set(o, "description", text_of(ctx, v));
    remember_object(agent, ctx, o, v, group);
  }
  return o;
}

static Json *to_exception_details(
    QJSCDPAgent *agent, JSContext *ctx, JSValueConst exc) {
  Json *d = json_object();
  json_set_int(d, "exceptionId", 1);
  json_set_int(d, "lineNumber", 0);
  json_set_int(d, "columnNumber", 0);

  Json *text = text_of(ctx, exc);
  json_set(d, "text", text ? text : json_string("Uncaught"));
  json_set(d, "exception", to_remote_object(agent, ctx, exc, NULL));
  return d;
}

/* ------------------------------------------------------------- scripts --- */

/* The script of a file. The same file can be loaded in several contexts: the
   one of `context` is the best answer. */
static const Script *find_script_by_url(
    QJSCDPAgent *agent, const char *url, int context) {
  const Script *found = NULL;
  if (!url) return NULL;
  for (int i = 0; i < agent->nscripts; i++) {
    const Script *s = &agent->scripts[i];
    if (strcmp(s->url, url) != 0) continue;
    if (s->context_id == context) return s;
    if (!found) found = s;
  }
  return found;
}

static const Script *find_script_by_id(
    QJSCDPAgent *agent, const char *script_id) {
  if (!script_id) return NULL;
  int id = atoi(script_id);
  for (int i = 0; i < agent->nscripts; i++)
    if (agent->scripts[i].id == id) return &agent->scripts[i];
  return NULL;
}

/* A breakpoint URL matches a script whose URL ends with it, so that a frontend
   that only knows "app.js" still binds against "http://localhost/app.js". */
static bool url_matches(const char *script_url, const char *wanted) {
  size_t n = strlen(script_url), m = strlen(wanted);
  return m <= n && strcmp(script_url + n - m, wanted) == 0;
}

static void announce_script(
    QJSCDPAgent *agent, const Script *script, bool everyone) {
  int lines = 0;
  for (const char *p = script->source; *p; p++)
    if (*p == '\n') lines++;

  Json *p = json_object();
  json_set_id(p, "scriptId", script->id);
  json_set_string(p, "url", script->url);
  json_set_int(p, "startLine", 0);
  json_set_int(p, "startColumn", 0);
  json_set_int(p, "endLine", lines);
  json_set_int(p, "endColumn", 0);
  json_set_int(p, "executionContextId", script->context_id);
  json_set_id(p, "hash", script->id);
  send_event_to(agent, "Debugger.scriptParsed", p, everyone);
}

/* --------------------------------------------------------- breakpoints --- */

/* CDP counts lines and columns from zero; the engine counts from one. */
static Json *make_location(int script_id, int line, int col) {
  Json *loc = json_object();
  json_set_id(loc, "scriptId", script_id);
  json_set_int(loc, "lineNumber", line > 0 ? line - 1 : 0);
  json_set_int(loc, "columnNumber", col > 0 ? col - 1 : 0);
  return loc;
}

static void announce_breakpoint(
    QJSCDPAgent *agent, const Breakpoint *bp, const Script *script) {
  Json *p = json_object();
  json_set_id(p, "breakpointId", bp->id);
  json_set(p, "location", make_location(script->id, bp->line, bp->col));
  send_event(agent, "Debugger.breakpointResolved", p);
}

/* Binds every breakpoint that named this script's URL but had no script to
   attach to when it was set. */
static void resolve_breakpoints(QJSCDPAgent *agent, const Script *script) {
  for (int i = 0; i < agent->nbps; i++) {
    Breakpoint *bp = &agent->bps[i];
    if (bp->resolved || !url_matches(script->url, bp->url)) continue;
    bp->resolved = true;
    announce_breakpoint(agent, bp, script);
  }
}

/* Does the condition hold in the innermost frame? One that throws does not. */
static bool condition_holds(
    QJSCDPAgent *agent, JSContext *ctx, const char *condition) {
  bool holds = false;

  agent->quiet++;
  JSValue v =
      JS_EvalInStackFrame(ctx, 0, condition, strlen(condition), "<condition>");
  if (JS_IsException(v)) {
    drop_exception(ctx);
  } else {
    holds = JS_ToBool(ctx, v) == 1;
    JS_FreeValue(ctx, v);
  }
  agent->quiet--;
  return holds;
}

/* The id of the breakpoint that stops the program here, or 0. A condition runs
   the program's code, which can change the list. */
static int breakpoint_at(
    QJSCDPAgent *agent, JSContext *ctx, const char *file, int line) {
  if (!agent->breakpoints_active || !file) return 0;
  for (int i = 0; i < agent->nbps && !agent->dead; i++) {
    const Breakpoint *bp = &agent->bps[i];
    if (bp->line != line || !url_matches(file, bp->url)) continue;
    const int id = bp->id;
    if (!bp->condition) return id;
    char *condition = copy_string(bp->condition);
    if (!condition) return id;
    const bool holds = condition_holds(agent, ctx, condition);
    free(condition);
    if (holds) return id;
  }
  return 0;
}

/* --------------------------------------------------------- call frames --- */

/* The frame's arguments, locals and captured variables, as one debuggee object
   the frontend can expand. */
static JSValue frame_scope_object(JSContext *ctx, int level) {
  JSDebugLocalVar *vars = NULL;
  int count = 0;
  JSValue scope = JS_NewObject(ctx);

  if (JS_IsException(scope) ||
      JS_GetLocalVariablesAtLevel(ctx, level, &vars, &count) < 0) {
    drop_exception(ctx);
    return JS_IsException(scope) ? JS_UNDEFINED : scope;
  }
  for (int i = 0; i < count; i++)
    if (JS_DefinePropertyValueStr(
            ctx, scope, vars[i].name, JS_DupValue(ctx, vars[i].value),
            JS_PROP_C_W_E) < 0)
      drop_exception(ctx);
  JS_FreeLocalVariables(ctx, vars, count);
  return scope;
}

/* What the protocol says about a frame, for a pause as well as for a trace. */
typedef struct {
  JSContext *ctx;
  const char *file, *func; /* to be released */
  int script_id, line, col;
} FrameInfo;

/* 0: a native frame, which is not shown. -1: there are no more. */
static int read_frame(
    QJSCDPAgent *agent, JSContext *ctx, int level, FrameInfo *f) {
  JSDebugFrameInfo info;

  if (JS_GetFrameInfoAtLevel(ctx, level, &info) < 0) return -1;
  if (info.is_native) return 0;
  f->ctx = info.realm;
  f->file = info.filename != JS_ATOM_NULL ? JS_AtomToCString(ctx, info.filename)
                                          : NULL;
  f->func = info.func_name != JS_ATOM_NULL
                ? JS_AtomToCString(ctx, info.func_name)
                : NULL;
  const Script *script =
      find_script_by_url(agent, f->file, context_id(agent, info.realm));
  f->script_id = script ? script->id : 0;
  f->line = info.line;
  f->col = info.col;
  return 1;
}

static void release_frame(JSContext *ctx, FrameInfo *f) {
  JS_FreeCString(ctx, f->file);
  JS_FreeCString(ctx, f->func);
}

/* quickjs names the top-level frame "<eval>"; the protocol calls it "global". */
static const char *frame_name(const char *func) {
  if (!func || !*func) return "";
  return strcmp(func, "<eval>") == 0 ? "global" : func;
}

static Json *call_frames(QJSCDPAgent *agent, JSContext *ctx) {
  Json *frames = json_array();
  FrameInfo f;
  int r;

  for (int level = 0; (r = read_frame(agent, ctx, level, &f)) >= 0; level++) {
    if (r == 0) continue;
    JSValue locals = frame_scope_object(f.ctx, level);
    Json *scope = json_object();
    json_set_string(scope, "type", "local");
    json_set(
        scope, "object", to_remote_object(agent, f.ctx, locals, "backtrace"));
    JS_FreeValue(f.ctx, locals);
    Json *scope_chain = json_array();
    json_push(scope_chain, scope);

    Json *frame = json_object();
    json_set_id(frame, "callFrameId", level);
    json_set_string(frame, "functionName", frame_name(f.func));
    json_set(frame, "location", make_location(f.script_id, f.line, f.col));
    json_set_string(frame, "url", f.file);
    json_set(frame, "scopeChain", scope_chain);
    json_set(frame, "this", to_remote_object(agent, f.ctx, JS_UNDEFINED, NULL));
    json_push(frames, frame);
    release_frame(ctx, &f);
  }
  return frames;
}

/* A frame as a trace has it. */
static Json *trace_frame(const FrameInfo *f) {
  Json *frame = make_location(f->script_id, f->line, f->col);
  json_set_string(frame, "functionName", frame_name(f->func));
  json_set_string(frame, "url", f->file);
  return frame;
}

/* ------------------------------------------------ stacks across time --- */

static AsyncStack *async_stack(QJSCDPAgent *agent, uint32_t id) {
  if (id == 0 || !agent->stacks) return NULL;
  AsyncStack *s = &agent->stacks[id % MAX_ASYNC_STACKS];
  return s->id == id ? s : NULL;
}

static void drop_stack(AsyncStack *s) {
  json_free(s->frames);
  free(s->own);
  memset(s, 0, sizeof(*s));
}

static uint32_t running_stack(const QJSCDPAgent *agent) {
  return agent->nrunning ? agent->running[agent->nrunning - 1] : 0;
}

/* Remembers the stack as it is. The oldest one makes room. `own` is taken over.
   Returns its id; without a frame that of the stack that led here. */
static uint32_t record_stack(
    QJSCDPAgent *agent, JSContext *ctx, const char *what, char *own) {
  Json *frames = json_array();
  FrameInfo f;
  int r, n = 0;

  for (int level = 0;
       n < MAX_ASYNC_FRAMES && (r = read_frame(agent, ctx, level, &f)) >= 0;
       level++) {
    if (r == 0) continue;
    json_push(frames, trace_frame(&f));
    release_frame(ctx, &f);
    n++;
  }
  if (n == 0 || !frames) {
    json_free(frames);
    free(own);
    return running_stack(agent);
  }
  if (++agent->next_stack == 0) agent->next_stack = 1;
  AsyncStack *s = &agent->stacks[agent->next_stack % MAX_ASYNC_STACKS];
  drop_stack(s);
  s->id = agent->next_stack;
  s->parent = running_stack(agent);
  s->what = own ? own : what;
  s->own = own;
  s->frames = frames;
  return s->id;
}

static void begin_running(QJSCDPAgent *agent, uint32_t stack) {
  if (grow(&agent->running, agent->nrunning, sizeof(uint32_t)))
    agent->running[agent->nrunning++] = stack;
}

static void end_running(QJSCDPAgent *agent) {
  if (agent->nrunning) agent->nrunning--;
}

/* What led to the job or task that runs, or NULL. */
static Json *async_trace(QJSCDPAgent *agent) {
  Json *first = NULL, *last = NULL;
  const AsyncStack *s = async_stack(agent, running_stack(agent));

  for (int n = 0; s && n < agent->async_depth; n++) {
    Json *trace = json_object();
    if (!trace) break;
    json_set_string(trace, "description", s->what);
    json_set(trace, "callFrames", json_copy(s->frames));
    if (last)
      json_set(last, "parent", trace);
    else
      first = trace;
    last = trace;
    /* an older one may have made room, and its place may be taken */
    s = s->parent && s->parent != s->id ? async_stack(agent, s->parent) : NULL;
  }
  return first;
}

/* A promise carries the number of the stack it was made on: that is where the
   program called then(), or waited. */
static void on_promise(
    JSContext *ctx, JSPromiseHookType type, JSValueConst promise,
    JSValueConst parent, void *opaque) {
  QJSCDPAgent *agent = opaque;

  if (agent->dead || type == JS_PROMISE_HOOK_RESOLVE) return;
  if (type == JS_PROMISE_HOOK_AFTER) {
    end_running(agent);
    return;
  }
  const JSAtom key = JS_ValueToAtom(ctx, agent->stack_key);
  if (type == JS_PROMISE_HOOK_BEFORE) {
    JSValue v = JS_GetProperty(ctx, promise, key);
    uint32_t id = 0;
    if (JS_IsException(v))
      drop_exception(ctx);
    else if (JS_IsNumber(v))
      JS_ToUint32(ctx, &id, v);
    JS_FreeValue(ctx, v);
    begin_running(agent, id);
  } else {
    JSDebugFrameInfo info;
    const bool native =
        JS_GetFrameInfoAtLevel(ctx, 0, &info) == 0 && info.is_native;
    const uint32_t id = record_stack(
        agent, ctx,
        !native ? "await" : JS_IsUndefined(parent) ? "Promise" : "Promise.then",
        NULL);
    /* an exception of the program's may be on its way */
    if (id && JS_DefinePropertyValue(
                  ctx, promise, key, JS_NewUint32(ctx, id), 0) < 0)
      drop_exception(ctx);
  }
  JS_FreeAtom(ctx, key);
}

static void set_async_depth(QJSCDPAgent *agent, int depth) {
  if (depth < 0) depth = 0;
  if (depth > 0 && agent->async_depth == 0) {
    if (agent->ntargets == 0) return;
    if (!agent->stacks)
      agent->stacks = calloc(MAX_ASYNC_STACKS, sizeof(AsyncStack));
    if (!agent->stacks) return;
    if (JS_IsUndefined(agent->stack_key)) {
      JSContext *ctx = agent->targets[0].ctx;
      agent->stack_key = JS_NewPrivateSymbol(ctx, "stack");
      if (JS_IsException(agent->stack_key)) {
        drop_exception(ctx);
        agent->stack_key = JS_UNDEFINED;
        return;
      }
    }
    JS_SetDebugPromiseHook(agent->rt, on_promise, agent);
  } else if (depth == 0 && agent->async_depth != 0) {
    JS_SetDebugPromiseHook(agent->rt, NULL, NULL);
    for (int i = 0; i < MAX_ASYNC_STACKS; i++) drop_stack(&agent->stacks[i]);
    agent->nrunning = agent->ntasks = 0;
  }
  agent->async_depth = depth;
}

static AsyncTask *find_task(QJSCDPAgent *agent, const void *task) {
  for (int i = 0; i < agent->ntasks; i++)
    if (agent->tasks[i].task == task) return &agent->tasks[i];
  return NULL;
}

void qjs_cdp_async_task_scheduled(
    QJSCDPAgent *agent, JSContext *ctx, const char *name, const void *task,
    bool recurring) {
  if (agent->dead || agent->async_depth == 0) return;
  char *own = copy_string(name ? name : "");
  AsyncTask *t = find_task(agent, task);
  if (!own || (!t && !grow(&agent->tasks, agent->ntasks, sizeof(AsyncTask)))) {
    free(own);
    return;
  }
  if (!t) t = &agent->tasks[agent->ntasks++];
  t->task = task;
  t->recurring = recurring;
  t->stack = record_stack(agent, ctx, NULL, own);
}

void qjs_cdp_async_task_canceled(QJSCDPAgent *agent, const void *task) {
  AsyncTask *t = agent->dead ? NULL : find_task(agent, task);
  if (t) *t = agent->tasks[--agent->ntasks];
}

void qjs_cdp_async_task_started(QJSCDPAgent *agent, const void *task) {
  if (agent->dead || agent->async_depth == 0) return;
  const AsyncTask *t = find_task(agent, task);
  begin_running(agent, t ? t->stack : 0);
}

void qjs_cdp_async_task_finished(QJSCDPAgent *agent, const void *task) {
  if (agent->dead || agent->async_depth == 0) return;
  const AsyncTask *t = find_task(agent, task);
  end_running(agent);
  if (t && !t->recurring) qjs_cdp_async_task_canceled(agent, task);
}

/* --------------------------------------------------------- black boxes --- */

/* Is the script's name one of those the frontend does not want to stop in?
   -1: a pattern is no regular expression. */
static int matches_pattern(QJSCDPAgent *agent, JSContext *ctx, const char *url) {
  int found = 0;

  if (!*url) return agent->box_anonymous;
  agent->quiet++;
  for (const Json *p = agent->patterns ? agent->patterns->first : NULL;
       p && found == 0; p = p->next) {
    static const char test[] = "((p, s) => new RegExp(p).test(s))";
    JSValue fn = JS_Eval(
        ctx, test, sizeof(test) - 1, "<pattern>", JS_EVAL_TYPE_GLOBAL);
    JSValue args[2] = {
        JS_NewString(ctx, p->text ? p->text : ""), JS_NewString(ctx, url)};
    JSValue r = JS_IsException(fn)
                    ? JS_EXCEPTION
                    : JS_Call(ctx, fn, JS_UNDEFINED, 2, (JSValueConst *)args);
    if (JS_IsException(r)) {
      drop_exception(ctx);
      found = -1;
    } else {
      found = JS_ToBool(ctx, r) == 1;
    }
    JS_FreeValue(ctx, r);
    JS_FreeValue(ctx, args[0]);
    JS_FreeValue(ctx, args[1]);
    JS_FreeValue(ctx, fn);
  }
  agent->quiet--;
  return found;
}

static void update_boxes(QJSCDPAgent *agent) {
  agent->boxing = false;
  for (int i = 0; i < agent->nscripts && agent->ntargets; i++) {
    Script *s = &agent->scripts[i];
    s->boxed = matches_pattern(agent, agent->targets[0].ctx, s->url) == 1;
    if (s->boxed || s->nranges) agent->boxing = true;
  }
}

static void set_box_patterns(QJSCDPAgent *agent, int id, const Json *params) {
  const Json *list = json_get(params, "patterns");
  Json *before = agent->patterns;
  const bool anonymous = agent->box_anonymous;

  if (!list || list->kind != J_ARRAY) {
    send_error(agent, id, "patterns are missing");
    return;
  }
  agent->patterns = json_copy(list);
  agent->box_anonymous = json_get_bool(params, "skipAnonymous", false);
  if (agent->ntargets &&
      matches_pattern(agent, agent->targets[0].ctx, "x") < 0) {
    json_free(agent->patterns);
    agent->patterns = before;
    agent->box_anonymous = anonymous;
    send_error(agent, id, "Pattern parser error");
    return;
  }
  json_free(before);
  update_boxes(agent);
  send_empty_result(agent, id);
}

static void set_box_ranges(QJSCDPAgent *agent, int id, const Json *params) {
  Script *s =
      (Script *)find_script_by_id(agent, json_get_string(params, "scriptId"));
  const Json *list = json_get(params, "positions");
  struct Position *ranges = NULL;
  const char *error = NULL;
  int n = 0, count = 0;

  if (!s || !list || list->kind != J_ARRAY) {
    send_error(agent, id, s ? "positions are missing"
                            : "No script with passed id.");
    return;
  }
  for (const Json *p = list->first; p; p = p->next) count++;
  if (count && !(ranges = calloc((size_t)count, sizeof(*ranges))))
    error = "Out of memory";
  for (const Json *p = list->first; p && !error; p = p->next, n++) {
    ranges[n].line = json_get_int(p, "lineNumber", -1);
    ranges[n].col = json_get_int(p, "columnNumber", -1);
    if (ranges[n].line < 0)
      error = "Position missing 'line' or 'line' < 0.";
    else if (ranges[n].col < 0)
      error = "Position missing 'column' or 'column' < 0.";
    else if (
        n && (ranges[n].line < ranges[n - 1].line ||
              (ranges[n].line == ranges[n - 1].line &&
               ranges[n].col <= ranges[n - 1].col)))
      error = "Input positions array is not sorted or contains duplicate "
              "values.";
  }
  if (error) {
    free(ranges);
    send_error(agent, id, error);
    return;
  }
  free(s->ranges);
  s->ranges = ranges;
  s->nranges = count;
  update_boxes(agent);
  send_empty_result(agent, id);
}

/* Is the place, as the engine counts, in a black box? */
static bool in_box(const Script *s, int line, int col) {
  int i = 0;
  if (!s) return false;
  if (s->boxed) return true;
  while (i < s->nranges &&
         (s->ranges[i].line < line - 1 ||
          (s->ranges[i].line == line - 1 && s->ranges[i].col <= col - 1)))
    i++;
  return i & 1;
}

static bool frame_in_box(const QJSCDPAgent *agent, const FrameInfo *f) {
  for (int i = 0; i < agent->nscripts; i++)
    if (agent->scripts[i].id == f->script_id)
      return in_box(&agent->scripts[i], f->line, f->col);
  return false;
}

/* Is the innermost function in one, or, with `all`, every function that runs? */
static bool stack_in_box(QJSCDPAgent *agent, JSContext *ctx, bool all) {
  FrameInfo f;
  int r;
  bool boxed = false;

  if (!agent->boxing) return false;
  for (int level = 0; (r = read_frame(agent, ctx, level, &f)) >= 0; level++) {
    if (r == 0) continue;
    boxed = frame_in_box(agent, &f);
    release_frame(ctx, &f);
    if (!all || !boxed) break;
  }
  return boxed;
}

/* ------------------------------------------------------------- pausing --- */

static void handle_message(QJSCDPAgent *agent, const char *json, size_t len);

/* Caller holds the lock. */
static char *take_message(QJSCDPAgent *agent, void **session) {
  if (agent->queue_len == 0) return NULL;
  char *msg = agent->queue[0];
  *session = agent->queue_session[0];
  agent->queue_len--;
  memmove(
      agent->queue, agent->queue + 1,
      sizeof(char *) * (size_t)agent->queue_len);
  memmove(
      agent->queue_session, agent->queue_session + 1,
      sizeof(void *) * (size_t)agent->queue_len);
  return msg;
}

/* Stops the JS thread here and answers the frontend from inside the engine
   until it is told to continue. This is the only reason the message queue
   exists: while this loop is running the JS thread cannot return to whatever
   would otherwise be pumping it. Takes ownership of data. */
static void pause_until_resumed(
    QJSCDPAgent *agent, JSContext *ctx, const char *reason, int breakpoint_id,
    Json *data) {
  void *outer = agent->session;

  agent->paused = true;
  agent->resumed = false;
  js_mutex_lock(&agent->lock);
  agent->pause_pending = false;
  js_mutex_unlock(&agent->lock);
  agent->mode = MODE_RUN;

  Json *params = json_object();
  json_set(params, "callFrames", call_frames(agent, ctx));
  json_set_string(params, "reason", reason);
  json_set(params, "data", data);
  if (agent->async_depth) {
    Json *before = async_trace(agent);
    if (before) json_set(params, "asyncStackTrace", before);
  }
  if (breakpoint_id > 0) {
    char bid[16];
    snprintf(bid, sizeof(bid), "%d", breakpoint_id);
    Json *hit = json_array();
    json_push(hit, json_string(bid));
    json_set(params, "hitBreakpoints", hit);
  }
  send_event(agent, "Debugger.paused", params);

  bool waited = false;
  js_mutex_lock(&agent->lock);
  for (;;) {
    void *session = NULL;
    if (agent->dead) break;
    char *msg = take_message(agent, &session);
    if (msg) {
      js_mutex_unlock(&agent->lock);
      agent->session = session;
      handle_message(agent, msg, strlen(msg));
      agent->session = outer;
      free(msg);
      js_mutex_lock(&agent->lock);
      continue;
    }
    if (agent->resumed) break;
    if (agent->wait) {
      js_mutex_unlock(&agent->lock);
      waited = true;
      agent->wait(agent->wait_opaque, true);
      js_mutex_lock(&agent->lock);
    } else {
      js_cond_wait(&agent->cond, &agent->lock);
    }
  }
  js_mutex_unlock(&agent->lock);
  if (waited && !agent->dead && agent->wait)
    agent->wait(agent->wait_opaque, false);

  agent->paused = false;
  /* the ids of the frames and what they showed end with the pause */
  if (!agent->dead) release_object_group(agent, "backtrace");
  send_event(agent, "Debugger.resumed", json_object());
}

/* Re-entrant: an evaluate issued from the pause loop runs instrumented code of
   its own, and stopping inside it would deadlock the frontend. */
static bool may_pause(const QJSCDPAgent *agent) {
  return !agent->paused && !agent->dead && agent->quiet == 0 &&
         agent->debugger_enabled && !agent->skip_all_pauses;
}

static int on_statement(
    JSContext *ctx, JSAtom filename, JSAtom funcname, int line, int col,
    int flags, void *opaque) {
  (void)funcname;
  (void)col;
  QJSCDPAgent *agent = opaque;

  if (!may_pause(agent)) return 0;
  enter(agent);

  const char *reason = NULL;
  int breakpoint_id = 0;

  js_mutex_lock(&agent->lock);
  const bool asked = agent->pause_pending;
  js_mutex_unlock(&agent->lock);

  if (asked) {
    reason = "other";
  } else if (flags & JS_DEBUG_TRACE_DEBUGGER_STMT) {
    reason = "debuggerStatement";
  } else if (agent->mode == MODE_PAUSE_NEXT) {
    reason = "other";
  } else if (agent->mode == MODE_STEP_INTO) {
    reason = "step";
  } else if (
      agent->mode == MODE_STEP_OVER &&
      JS_GetStackDepth(ctx) <= agent->step_depth) {
    reason = "step";
  } else if (
      agent->mode == MODE_STEP_OUT &&
      JS_GetStackDepth(ctx) < agent->step_depth) {
    reason = "step";
  }
  /* a breakpoint in a black box is there because somebody wants it */
  if (reason && stack_in_box(agent, ctx, false)) reason = NULL;

  if (!reason && filename != JS_ATOM_NULL && agent->nbps != 0) {
    const char *file = JS_AtomToCString(ctx, filename);
    breakpoint_id = breakpoint_at(agent, ctx, file, line);
    if (breakpoint_id) reason = "other";
    if (file) JS_FreeCString(ctx, file);
  }

  if (reason && !agent->dead)
    pause_until_resumed(agent, ctx, reason, breakpoint_id, NULL);
  leave(agent);
  return 0;
}

static void on_exception(
    JSContext *ctx, JSValueConst exception, bool uncaught, void *opaque) {
  QJSCDPAgent *agent = opaque;

  if (!may_pause(agent) ||
      !(agent->exceptions & (uncaught ? EXC_UNCAUGHT : EXC_CAUGHT)) ||
      stack_in_box(agent, ctx, uncaught))
    return;
  enter(agent);
  /* describing it can run its toString(), which must not stop */
  agent->quiet++;
  Json *data = to_remote_object(agent, ctx, exception, "backtrace");
  agent->quiet--;
  json_set_bool(data, "uncaught", uncaught);
  if (agent->dead)
    json_free(data);
  else
    pause_until_resumed(agent, ctx, "exception", 0, data);
  leave(agent);
}

/* The engine asks at each throw only while somebody wants to know. */
static void watch_exceptions(QJSCDPAgent *agent) {
  const bool on = agent->debugger_enabled && agent->exceptions != 0;
  for (int i = 0; i < agent->ntargets; i++)
    JS_SetDebugExceptionHandler(
        agent->targets[i].ctx, on ? on_exception : NULL, on ? agent : NULL);
}

static void resume_with(QJSCDPAgent *agent, PauseMode mode) {
  agent->mode = mode;
  agent->step_depth =
      agent->ntargets ? JS_GetStackDepth(agent->targets[0].ctx) : 0;
  js_mutex_lock(&agent->lock);
  agent->resumed = true;
  js_cond_broadcast(&agent->cond);
  js_mutex_unlock(&agent->lock);
}

/* ------------------------------------------------------------- methods --- */

/* A Runtime.CallArgument as a value of the program. On failure `*error` says
   why, and the result is undefined. */
static JSValue call_argument(
    QJSCDPAgent *agent, JSContext *ctx, const Json *arg, const char **error) {
  const char *object_id = json_get_string(arg, "objectId");
  const char *name = json_get_string(arg, "unserializableValue");
  const Json *value = json_get(arg, "value");

  if (object_id) {
    const RemoteObject *r = find_object(agent, object_id);
    if (r) return JS_DupValue(ctx, r->value);
    *error = "No object found for the given objectId";
    return JS_UNDEFINED;
  }
  if (name) {
    static const struct {
      const char *name;
      double value;
    } numbers[] = {
        {"NaN", NAN},
        {"Infinity", INFINITY},
        {"-Infinity", -INFINITY},
        {"-0", -0.0}};
    for (size_t i = 0; i < countof(numbers); i++)
      if (strcmp(name, numbers[i].name) == 0)
        return JS_NewFloat64(ctx, numbers[i].value);
    /* a bigint: digits and an `n` */
    const char *digits = name + (*name == '-');
    const size_t n = strspn(digits, "0123456789");
    if (n != 0 && strcmp(digits + n, "n") == 0) {
      agent->quiet++;
      JSValue v =
          JS_Eval(ctx, name, strlen(name), "<argument>", JS_EVAL_TYPE_GLOBAL);
      agent->quiet--;
      if (!JS_IsException(v)) return v;
      drop_exception(ctx);
    }
    *error = "Invalid unserializableValue";
    return JS_UNDEFINED;
  }
  if (value) {
    size_t len = 0;
    char *text = json_print(value, &len);
    if (text) {
      JSValue v = JS_ParseJSON(ctx, text, len, "<argument>");
      free(text);
      if (!JS_IsException(v)) return v;
      drop_exception(ctx);
    }
    *error = "Invalid value";
  }
  return JS_UNDEFINED;
}

/* Takes ownership of value. Answers with the CDP shape shared by everything
   that evaluates. */
static void send_evaluation(
    QJSCDPAgent *agent, JSContext *ctx, int id, JSValue value,
    const char *group, bool by_value) {
  Json *result = json_object();

  /* what describes the result runs code of the program */
  agent->quiet++;
  if (JS_IsException(value)) {
    JSValue exc = JS_GetException(ctx);
    json_set(result, "result", to_remote_object(agent, ctx, exc, group));
    json_set(
        result, "exceptionDetails", to_exception_details(agent, ctx, exc));
    JS_FreeValue(ctx, exc);
  } else if (by_value && JS_IsObject(value)) {
    JSValue text = JS_JSONStringify(ctx, value, JS_UNDEFINED, JS_UNDEFINED);
    if (JS_IsException(text)) {
      drop_exception(ctx);
      json_free(result);
      result = NULL;
    } else {
      Json *o = json_object();
      json_set_string(
          o, "type", JS_IsFunction(ctx, value) ? "function" : "object");
      if (JS_IsString(text)) {
        Json *v = text_of(ctx, text);
        if (v) v->kind = J_RAW;
        json_set(o, "value", v);
      }
      json_set(result, "result", o);
    }
    JS_FreeValue(ctx, text);
  } else {
    json_set(result, "result", to_remote_object(agent, ctx, value, group));
  }
  JS_FreeValue(ctx, value);
  agent->quiet--;
  if (result)
    send_result(agent, id, result);
  else
    send_error(agent, id, "Object couldn't be returned by value");
}

/* ---- waiting for promises ---- */

static void waiting_unlink(Waiting *w) {
  if (!w->agent) return;
  for (Waiting **p = &w->agent->waiting; *p; p = &(*p)->next)
    if (*p == w) {
      *p = w->next;
      break;
    }
  w->agent = NULL;
}

/* The collector freed the functions of a promise. No message is sent from
   here: it could run code of the embedder's in the middle of a collection. */
static void waiting_free(Waiting *w) {
  if (w->agent) {
    w->lost = true;
    return;
  }
  free(w->group);
  free(w);
}

static void *waiting_buffer(
    JSRuntime *rt, void *opaque, void *ptr, size_t size) {
  (void)rt;
  (void)opaque;
  if (size == 0) waiting_free(ptr);
  return NULL;
}

/* Answers those whose promise nobody can settle any more; with `ctx`, all of
   that context. */
static void answer_lost(QJSCDPAgent *agent, const JSContext *ctx) {
  for (Waiting *w = agent->waiting, *next; w; w = next) {
    next = w->next;
    if (!w->lost && w->ctx != ctx) continue;
    void *outer = agent->session;
    const bool lost = w->lost;
    const int id = w->id;
    agent->session = w->session;
    waiting_unlink(w);
    if (lost) waiting_free(w);
    send_error(
        agent, id,
        lost ? "Promise was collected" : "Execution context was destroyed.");
    agent->session = outer;
    next = agent->waiting; /* sending can change the list */
  }
}

static JSValue on_settled(
    JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int rejected,
    JSValueConst *data) {
  size_t size = 0;
  Waiting *w = (Waiting *)JS_GetArrayBuffer(ctx, &size, data[0]);
  (void)self;
  if (!w || !w->agent) return JS_UNDEFINED;
  QJSCDPAgent *agent = w->agent;
  void *outer = agent->session;
  JSValue v = JS_DupValue(ctx, argc > 0 ? argv[0] : JS_UNDEFINED);

  enter(agent);
  JS_DupContext(ctx);
  agent->session = w->session;
  waiting_unlink(w);
  send_evaluation(
      agent, ctx, w->id, rejected ? JS_Throw(ctx, v) : v, w->group,
      w->by_value);
  agent->session = outer;
  JS_FreeContext(ctx);
  leave(agent);
  return JS_UNDEFINED;
}

/* Answers when the promise is settled. False: it cannot be waited for. */
static bool wait_for(
    QJSCDPAgent *agent, JSContext *ctx, int id, JSValueConst promise,
    const char *group, bool by_value) {
  Waiting *w = calloc(1, sizeof(*w));
  JSValue data = JS_UNDEFINED, then[2] = {JS_UNDEFINED, JS_UNDEFINED};
  bool ok = false;

  if (!w) return false;
  if (group && !(w->group = copy_string(group))) {
    free(w);
    return false;
  }
  w->ctx = ctx;
  w->session = agent->session;
  w->id = id;
  w->by_value = by_value;
  data = JS_NewArrayBuffer(
      ctx, (uint8_t *)w, sizeof(*w), 0, waiting_buffer, NULL, false);
  if (JS_IsException(data)) {
    drop_exception(ctx);
    waiting_free(w);
    return false;
  }
  w->agent = agent;
  w->next = agent->waiting;
  agent->waiting = w;
  for (int i = 0; i < 2; i++)
    then[i] = JS_NewCFunctionData(ctx, on_settled, 1, i, 1, &data);
  if (!JS_IsException(then[0]) && !JS_IsException(then[1])) {
    const JSAtom name = JS_NewAtom(ctx, "then");
    agent->quiet++;
    JSValue r = JS_Invoke(ctx, promise, name, 2, (JSValueConst *)then);
    agent->quiet--;
    JS_FreeAtom(ctx, name);
    ok = !JS_IsException(r);
    JS_FreeValue(ctx, r);
  }
  if (!ok) {
    drop_exception(ctx);
    waiting_unlink(w);
  }
  JS_FreeValue(ctx, then[0]);
  JS_FreeValue(ctx, then[1]);
  JS_FreeValue(ctx, data);
  return ok;
}

/* Takes ownership of value. Answers a request that ran something, now or, with
   `awaitPromise`, when the promise it gave is settled. */
static void answer_evaluation(
    QJSCDPAgent *agent, JSContext *ctx, int id, JSValue v, const Json *params,
    const char *group) {
  const bool by_value = json_get_bool(params, "returnByValue", false);

  if (!agent->dead && json_get_bool(params, "awaitPromise", false) &&
      JS_IsPromise(v)) {
    const JSPromiseStateEnum state = JS_PromiseState(ctx, v);
    if (state == JS_PROMISE_PENDING) {
      if (!wait_for(agent, ctx, id, v, group, by_value))
        send_error(agent, id, "The promise cannot be waited for");
      JS_FreeValue(ctx, v);
      return;
    }
    JSValue settled = JS_PromiseResult(ctx, v);
    JS_FreeValue(ctx, v);
    v = state == JS_PROMISE_REJECTED ? JS_Throw(ctx, settled) : settled;
  }
  send_evaluation(agent, ctx, id, v, group, by_value);
}

static void call_function_on(QJSCDPAgent *agent, int id, const Json *params) {
  const char *decl = json_get_string(params, "functionDeclaration");
  const char *object_id = json_get_string(params, "objectId");
  const char *group = json_get_string(params, "objectGroup");
  const Json *list = json_get(params, "arguments");
  const bool silent = json_get_bool(params, "silent", false);
  const char *error = NULL;
  JSContext *ctx;
  JSValue self = JS_UNDEFINED, fn = JS_UNDEFINED, *args = NULL;
  char *source = NULL, *own_group = NULL;
  int n = 0, count = 0;

  if (!decl) {
    send_error(agent, id, "Runtime.callFunctionOn needs a functionDeclaration");
    return;
  }
  if (object_id) {
    const RemoteObject *r = find_object(agent, object_id);
    if (!r) {
      send_error(agent, id, "No object found for the given objectId");
      return;
    }
    ctx = JS_DupContext(r->ctx);
    self = JS_DupValue(ctx, r->value);
    /* the result belongs to the group of the object it was asked of */
    if (!group && r->group) group = own_group = copy_string(r->group);
  } else {
    if (!json_get(params, "executionContextId")) {
      send_error(
          agent, id, "Either objectId or executionContextId must be specified");
      return;
    }
    ctx = wanted_context(agent, params, "executionContextId");
    if (!ctx) {
      send_error_code(agent, id, -32600, "Unknown execution context id");
      return;
    }
    JS_DupContext(ctx);
  }

  if (list && list->kind == J_ARRAY)
    for (const Json *a = list->first; a; a = a->next) count++;
  args = malloc(sizeof(*args) * (size_t)(count + 1));
  const size_t len = strlen(decl);
  source = malloc(len + 4);
  if (!args || !source) {
    send_error(agent, id, "Out of memory");
    goto done;
  }
  if (count)
    for (const Json *a = list->first; a; a = a->next) {
      args[n++] = call_argument(agent, ctx, a, &error);
      if (error) {
        send_error(agent, id, error);
        goto done;
      }
    }

  /* a comment may end the declaration */
  source[0] = '(';
  memcpy(source + 1, decl, len);
  memcpy(source + 1 + len, "\n)", 3);
  if (silent) agent->quiet++;
  fn = JS_Eval(ctx, source, len + 3, "<call>", JS_EVAL_TYPE_GLOBAL);
  if (!JS_IsException(fn) && !JS_IsFunction(ctx, fn)) {
    if (silent) agent->quiet--;
    send_error(
        agent, id, "Given expression does not evaluate to a function");
    goto done;
  }
  JSValue v = JS_IsException(fn)
                  ? JS_EXCEPTION
                  : JS_Call(ctx, fn, self, n, (JSValueConst *)args);
  if (silent) agent->quiet--;

  answer_evaluation(agent, ctx, id, v, params, group);

done:
  for (int i = 0; i < n; i++) JS_FreeValue(ctx, args[i]);
  JS_FreeValue(ctx, fn);
  JS_FreeValue(ctx, self);
  JS_FreeContext(ctx);
  free(args);
  free(source);
  free(own_group);
}

static void send_properties(QJSCDPAgent *agent, int id, const Json *params) {
  const RemoteObject *remote =
      find_object(agent, json_get_string(params, "objectId"));
  if (!remote) {
    send_error(agent, id, "No object found for the given objectId");
    return;
  }

  /* describing a property remembers it, which can move the table that `remote`
     points into, and runs code that can let go of the object */
  JSContext *ctx = JS_DupContext(remote->ctx);
  const JSValue target = JS_DupValue(ctx, remote->value);

  /* Not JS_GPN_ENUM_ONLY: the frontend asked for own properties and expects the
     non-enumerable ones too, which is how an empty array still has a `length`
     to show. */
  JSPropertyEnum *props = NULL;
  uint32_t count = 0;
  agent->quiet++;
  if (JS_GetOwnPropertyNames(
          ctx, &props, &count, target, JS_GPN_STRING_MASK) < 0) {
    agent->quiet--;
    drop_exception(ctx);
    JS_FreeValue(ctx, target);
    JS_FreeContext(ctx);
    send_error(agent, id, "Could not read the object's properties");
    return;
  }

  Json *list = json_array();
  for (uint32_t i = 0; i < count; i++) {
    const char *name = JS_AtomToCString(ctx, props[i].atom);

    JSPropertyDescriptor desc;
    int described = JS_GetOwnProperty(ctx, &desc, target, props[i].atom);
    if (described < 0) drop_exception(ctx);
    const int flags = described > 0 ? desc.flags : 0;

    Json *entry = json_object();
    json_set_string(entry, "name", name);
    json_set_bool(entry, "isOwn", true);
    json_set_bool(entry, "writable", (flags & JS_PROP_WRITABLE) != 0);
    json_set_bool(entry, "configurable", (flags & JS_PROP_CONFIGURABLE) != 0);
    json_set_bool(entry, "enumerable", (flags & JS_PROP_ENUMERABLE) != 0);

    if (flags & JS_PROP_GETSET) {
      /* An accessor is described, not invoked. Reading it to fill in a value
         would run the program's own code to answer a question about it. */
      if (!JS_IsUndefined(desc.getter))
        json_set(entry, "get", to_remote_object(agent, ctx, desc.getter, NULL));
      if (!JS_IsUndefined(desc.setter))
        json_set(entry, "set", to_remote_object(agent, ctx, desc.setter, NULL));
    } else if (described > 0) {
      json_set(entry, "value", to_remote_object(agent, ctx, desc.value, NULL));
    }
    if (described > 0) {
      JS_FreeValue(ctx, desc.value);
      JS_FreeValue(ctx, desc.getter);
      JS_FreeValue(ctx, desc.setter);
    }
    json_push(list, entry);
    if (name) JS_FreeCString(ctx, name);
  }
  agent->quiet--;
  JS_FreePropertyEnum(ctx, props, count);
  JS_FreeValue(ctx, target);
  JS_FreeContext(ctx);

  Json *result = json_object();
  json_set(result, "result", list);
  send_result(agent, id, result);
}

static Breakpoint *add_breakpoint(
    QJSCDPAgent *agent, const char *url, const char *condition) {
  char *u = copy_string(url);
  char *c = condition && *condition ? copy_string(condition) : NULL;

  if (!u || (condition && *condition && !c) ||
      !grow(&agent->bps, agent->nbps, sizeof(Breakpoint))) {
    free(u);
    free(c);
    return NULL;
  }
  Breakpoint *bp = &agent->bps[agent->nbps++];
  memset(bp, 0, sizeof(*bp));
  bp->url = u;
  bp->condition = c;
  return bp;
}

static void set_breakpoint_by_url(
    QJSCDPAgent *agent, int id, const Json *params) {
  const char *url = json_get_string(params, "url");
  if (!url) {
    send_error(agent, id, "Debugger.setBreakpointByUrl needs a url");
    return;
  }

  Breakpoint *bp =
      add_breakpoint(agent, url, json_get_string(params, "condition"));
  if (!bp) {
    send_error(agent, id, "Out of memory");
    return;
  }
  bp->id = ++agent->next_bp_id;
  bp->line = json_get_int(params, "lineNumber", 0) + 1;
  bp->col = json_get_int(params, "columnNumber", 0) + 1;

  Json *locations = json_array();
  for (int i = 0; i < agent->nscripts; i++) {
    if (!url_matches(agent->scripts[i].url, url)) continue;
    bp->resolved = true;
    json_push(
        locations, make_location(agent->scripts[i].id, bp->line, bp->col));
  }

  Json *result = json_object();
  json_set_id(result, "breakpointId", bp->id);
  json_set(result, "locations", locations);
  send_result(agent, id, result);
}

static void remove_breakpoint(QJSCDPAgent *agent, const Json *params) {
  const char *bid = json_get_string(params, "breakpointId");
  if (!bid) return;
  int wanted = atoi(bid);
  for (int i = 0; i < agent->nbps; i++) {
    if (agent->bps[i].id != wanted) continue;
    free(agent->bps[i].url);
    free(agent->bps[i].condition);
    agent->bps[i] = agent->bps[--agent->nbps];
    break;
  }
}

/* The context of the function in a frame of the paused program, counted, and
   the frame's level. NULL: there is no such frame. */
static JSContext *paused_frame(
    QJSCDPAgent *agent, const Json *params, int *level) {
  const char *frame_id = json_get_string(params, "callFrameId");
  JSDebugFrameInfo info;

  if (!frame_id || !agent->paused || agent->ntargets == 0) return NULL;
  *level = atoi(frame_id);
  if (JS_GetFrameInfoAtLevel(agent->targets[0].ctx, *level, &info) < 0 ||
      !info.realm)
    return NULL;
  return JS_DupContext(info.realm);
}

/* Writes a local in a frame that is stopped, so that the frontend's "edit
   value" reaches the live frame rather than a copy of it. */
static void set_variable_value(QJSCDPAgent *agent, int id, const Json *params) {
  const char *name = json_get_string(params, "variableName");
  const char *error = NULL;
  int level = 0;
  JSContext *ctx = name ? paused_frame(agent, params, &level) : NULL;

  if (!ctx) {
    send_error(
        agent, id, "Debugger.setVariableValue needs a call frame and a name");
    return;
  }
  JSValue value =
      call_argument(agent, ctx, json_get(params, "newValue"), &error);
  if (!error) {
    const int rc = JS_SetVariableAtLevel(ctx, level, name, value);
    if (rc == -2)
      error = "That binding is a constant";
    else if (rc != 0)
      error = "No such variable in that call frame";
  }
  JS_FreeContext(ctx);
  if (error)
    send_error(agent, id, error);
  else
    send_empty_result(agent, id);
}

static void evaluate(QJSCDPAgent *agent, int id, const Json *params) {
  const char *expr = json_get_string(params, "expression");
  /* A contextId naming some other execution context is an invalid request, not
     an evaluation: answering it would run the expression in the wrong place and
     the frontend would never know. */
  JSContext *ctx = wanted_context(agent, params, "contextId");
  if (!ctx) {
    send_error_code(agent, id, -32600, "Unknown execution context id");
    return;
  }
  JS_DupContext(ctx);
  const bool silent = json_get_bool(params, "silent", false);
  if (silent) agent->quiet++;
  JSValue v = expr ? JS_Eval(
                         ctx, expr, strlen(expr), "<evaluate>",
                         JS_EVAL_TYPE_GLOBAL)
                   : JS_UNDEFINED;
  if (silent) agent->quiet--;
  answer_evaluation(
      agent, ctx, id, v, params, json_get_string(params, "objectGroup"));
  JS_FreeContext(ctx);
}

static void evaluate_on_call_frame(
    QJSCDPAgent *agent, int id, const Json *params) {
  const char *expr = json_get_string(params, "expression");
  int level = 0;
  JSContext *ctx = paused_frame(agent, params, &level);
  if (!ctx) {
    send_error(agent, id, "Can only evaluate on a call frame while paused");
    return;
  }
  JSValue v = expr ? JS_EvalInStackFrame(
                         ctx, level, expr, strlen(expr), "<evaluate>")
                   : JS_UNDEFINED;
  send_evaluation(
      agent, ctx, id, v, json_get_string(params, "objectGroup"),
      json_get_bool(params, "returnByValue", false));
  JS_FreeContext(ctx);
}

/* ------------------------------------------------------------ dispatch --- */

static bool is(const char *method, const char *name) {
  return strcmp(method, name) == 0;
}

/* Every method dispatch() answers. Kept beside it rather than derived from it
   because the frontend needs the answer before the message is queued, on
   another thread; CDPTest.EveryAdvertisedMethodIsImplemented keeps the two
   honest. */
static const char *const kMethods[] = {
    "Runtime.evaluate",
    "Runtime.callFunctionOn",
    "Runtime.getProperties",
    "Runtime.releaseObject",
    "Runtime.releaseObjectGroup",
    "Runtime.getHeapUsage",
    "Runtime.discardConsoleEntries",
    "Debugger.enable",
    "Debugger.disable",
    "Debugger.setBreakpointByUrl",
    "Debugger.removeBreakpoint",
    "Debugger.setBreakpointsActive",
    "Debugger.resume",
    "Debugger.stepOver",
    "Debugger.stepInto",
    "Debugger.stepOut",
    "Debugger.pause",
    "Debugger.evaluateOnCallFrame",
    "Debugger.setVariableValue",
    "Debugger.getScriptSource",
    "Debugger.setPauseOnExceptions",
    "Debugger.setAsyncCallStackDepth",
    "Debugger.setBlackboxPatterns",
    "Debugger.setBlackboxedRanges",
    "Debugger.setSkipAllPauses",
};

bool qjs_cdp_handles(const char *method) {
  if (!method) return false;
  for (size_t i = 0; i < countof(kMethods); i++)
    if (is(method, kMethods[i])) return true;
  return false;
}

static void dispatch(
    QJSCDPAgent *agent, int id, const char *method, const Json *params) {
  /* --- Runtime --- */
  if (is(method, "Runtime.evaluate")) {
    evaluate(agent, id, params);

  } else if (is(method, "Runtime.callFunctionOn")) {
    call_function_on(agent, id, params);

  } else if (is(method, "Runtime.getProperties")) {
    send_properties(agent, id, params);

  } else if (is(method, "Runtime.releaseObject")) {
    /* Releasing something already released is an error, not a no-op: the
       frontend is telling us about a reference it believes it holds. */
    if (release_object(agent, json_get_string(params, "objectId")))
      send_empty_result(agent, id);
    else
      send_error(agent, id, "No object found for the given objectId");

  } else if (is(method, "Runtime.releaseObjectGroup")) {
    release_object_group(agent, json_get_string(params, "objectGroup"));
    send_empty_result(agent, id);

  } else if (is(method, "Runtime.getHeapUsage")) {
    JSMemoryUsage usage;
    JS_ComputeMemoryUsage(agent->rt, &usage);
    Json *result = json_object();
    json_set_int(result, "usedSize", usage.memory_used_size);
    json_set_int(result, "totalSize", usage.malloc_size);
    send_result(agent, id, result);

  } else if (is(method, "Runtime.discardConsoleEntries")) {
    /* the agent keeps no console entries */
    send_empty_result(agent, id);

    /* --- Debugger --- */
  } else if (is(method, "Debugger.enable")) {
    /* Enabling is safe to act on directly -- one more frontend watching cannot
       hurt another. DISABLING is not, which is why it is the embedder that
       turns this back off, once it knows no session wants it any more. */
    qjs_cdp_set_debugger_enabled(agent, true);
    for (int i = 0; i < agent->nscripts; i++)
      announce_script(agent, &agent->scripts[i], false);
    send_empty_result(agent, id);

  } else if (is(method, "Debugger.disable")) {
    send_empty_result(agent, id);

  } else if (is(method, "Debugger.setBreakpointByUrl")) {
    set_breakpoint_by_url(agent, id, params);

  } else if (is(method, "Debugger.removeBreakpoint")) {
    remove_breakpoint(agent, params);
    send_empty_result(agent, id);

  } else if (is(method, "Debugger.setBreakpointsActive")) {
    agent->breakpoints_active = json_get_bool(params, "active", true);
    send_empty_result(agent, id);

  } else if (
      is(method, "Debugger.resume") || is(method, "Debugger.stepOver") ||
      is(method, "Debugger.stepInto") || is(method, "Debugger.stepOut")) {
    send_empty_result(agent, id);
    if (!agent->dead)
      resume_with(
          agent, is(method, "Debugger.resume")     ? MODE_RUN
                 : is(method, "Debugger.stepOver") ? MODE_STEP_OVER
                 : is(method, "Debugger.stepInto") ? MODE_STEP_INTO
                                                   : MODE_STEP_OUT);

  } else if (is(method, "Debugger.pause")) {
    qjs_cdp_pause(agent);
    send_empty_result(agent, id);

  } else if (is(method, "Debugger.evaluateOnCallFrame")) {
    evaluate_on_call_frame(agent, id, params);

  } else if (is(method, "Debugger.setVariableValue")) {
    set_variable_value(agent, id, params);

  } else if (is(method, "Debugger.getScriptSource")) {
    const Script *script =
        find_script_by_id(agent, json_get_string(params, "scriptId"));
    if (!script) {
      send_error(agent, id, "No script with that scriptId");
    } else {
      Json *result = json_object();
      json_set_string(result, "scriptSource", script->source);
      send_result(agent, id, result);
    }

  } else if (is(method, "Debugger.setSkipAllPauses")) {
    agent->skip_all_pauses = json_get_bool(params, "skip", false);
    send_empty_result(agent, id);

  } else if (is(method, "Debugger.setPauseOnExceptions")) {
    static const char *const states[] = {"none", "caught", "uncaught", "all"};
    const char *state = json_get_string(params, "state");
    for (int i = 0; state && i < (int)countof(states); i++)
      if (strcmp(state, states[i]) == 0) {
        agent->exceptions = i; /* a state's place is its EXC_* bits */
        watch_exceptions(agent);
        send_empty_result(agent, id);
        return;
      }
    send_error(agent, id, "Unknown pause on exceptions mode");

  } else if (is(method, "Debugger.setAsyncCallStackDepth")) {
    const int depth = json_get_int(params, "maxDepth", 0);
    set_async_depth(agent, depth);
    if (depth > 0 && agent->async_depth == 0)
      send_error(agent, id, "Out of memory");
    else
      send_empty_result(agent, id);

  } else if (is(method, "Debugger.setBlackboxPatterns")) {
    set_box_patterns(agent, id, params);

  } else if (is(method, "Debugger.setBlackboxedRanges")) {
    set_box_ranges(agent, id, params);
  }
}

static void handle_message(QJSCDPAgent *agent, const char *json, size_t len) {
  Json *msg = json_parse(json, len);
  if (!msg) return;

  const int id = json_get_int(msg, "id", 0);
  const char *method = json_get_string(msg, "method");
  if (method)
    dispatch(agent, id, method, json_get(msg, "params"));
  else
    send_error(agent, id, "Message had no method");
  json_free(msg);
}

/* -------------------------------------------------------- the C API ------ */

QJSCDPAgent *qjs_cdp_new(
    JSContext *ctx, int execution_context_id, QJSCDPSendFunc *send,
    void *send_opaque) {
  QJSCDPAgent *agent = calloc(1, sizeof(*agent));
  if (!agent) return NULL;
  agent->rt = JS_GetRuntime(ctx);
  agent->send = send;
  agent->send_opaque = send_opaque;
  agent->breakpoints_active = true;
  agent->mode = MODE_RUN;
  agent->stack_key = JS_UNDEFINED;
  if (!qjs_cdp_add_context(agent, ctx, execution_context_id)) {
    free(agent);
    return NULL;
  }
  js_mutex_init(&agent->lock);
  js_cond_init(&agent->cond);
  return agent;
}

bool qjs_cdp_add_context(QJSCDPAgent *agent, JSContext *ctx, int id) {
  if (agent->dead || JS_GetRuntime(ctx) != agent->rt) return false;
  Target *t = find_target(agent, ctx);
  if (!t) {
    if (!grow(&agent->targets, agent->ntargets, sizeof(Target))) return false;
    t = &agent->targets[agent->ntargets++];
    t->ctx = ctx;
    JS_SetDebugTraceHandler(ctx, on_statement, agent);
    JS_SetDebugTraceArmed(ctx, agent->debugger_enabled);
    watch_exceptions(agent);
  }
  t->id = id;
  return true;
}

static void unhook(JSContext *ctx) {
  JS_SetDebugTraceHandler(ctx, NULL, NULL);
  JS_SetDebugExceptionHandler(ctx, NULL, NULL);
}

void qjs_cdp_remove_context(QJSCDPAgent *agent, JSContext *ctx) {
  Target *t = agent->dead ? NULL : find_target(agent, ctx);
  if (!t) return;
  enter(agent);
  JS_DupContext(ctx);
  unhook(ctx);
  agent->ntargets--;
  memmove(
      t, t + 1,
      sizeof(*t) * (size_t)(agent->ntargets - (int)(t - agent->targets)));
  for (int i = agent->nobjs - 1; i >= 0; i--)
    if (i < agent->nobjs && agent->objs[i].ctx == ctx) forget_object(agent, i);
  answer_lost(agent, ctx);
  JS_FreeContext(ctx);
  leave(agent);
}

void qjs_cdp_free(QJSCDPAgent *agent) {
  if (!agent || agent->dead) return;
  for (int i = 0; i < agent->ntargets; i++) unhook(agent->targets[i].ctx);
  if (agent->async_depth) JS_SetDebugPromiseHook(agent->rt, NULL, NULL);
  JS_FreeValueRT(agent->rt, agent->stack_key);
  agent->stack_key = JS_UNDEFINED;
  while (agent->waiting) {
    Waiting *w = agent->waiting;
    waiting_unlink(w);
    if (w->lost) waiting_free(w);
  }
  /* the calls that are running hold a count of the context they work in */
  agent->ntargets = 0;
  agent->dead = true;
  agent->debugger_enabled = false;
  enter(agent);
  while (agent->nobjs) forget_object(agent, agent->nobjs - 1);
  leave(agent);
}

static void destroy_agent(QJSCDPAgent *agent) {
  for (int i = 0; i < agent->nscripts; i++) {
    free(agent->scripts[i].url);
    free(agent->scripts[i].source);
    free(agent->scripts[i].ranges);
  }
  for (int i = 0; i < agent->nbps; i++) {
    free(agent->bps[i].url);
    free(agent->bps[i].condition);
  }
  for (int i = 0; i < agent->queue_len; i++) free(agent->queue[i]);

  for (int i = 0; agent->stacks && i < MAX_ASYNC_STACKS; i++)
    drop_stack(&agent->stacks[i]);
  json_free(agent->patterns);

  free(agent->stacks);
  free(agent->running);
  free(agent->tasks);
  free(agent->targets);
  free(agent->objs);
  free(agent->scripts);
  free(agent->bps);
  free(agent->queue);
  free(agent->queue_session);

  js_cond_destroy(&agent->cond);
  js_mutex_destroy(&agent->lock);
  free(agent);
}

void qjs_cdp_send_message(
    QJSCDPAgent *agent, void *session, const char *json, size_t len) {
  char *copy = malloc(len + 1);
  if (copy) {
    memcpy(copy, json, len);
    copy[len] = '\0';
  }

  js_mutex_lock(&agent->lock);
  if (copy && agent->queue_len == agent->queue_cap) {
    const size_t cap = agent->queue_cap ? (size_t)agent->queue_cap * 2 : 8;
    char **q = realloc(agent->queue, sizeof(char *) * cap);
    void **s = q ? realloc(agent->queue_session, sizeof(void *) * cap) : NULL;
    if (q) agent->queue = q;
    if (s) {
      agent->queue_session = s;
      agent->queue_cap = (int)cap;
    } else {
      free(copy);
      copy = NULL;
    }
  }
  if (copy) {
    agent->queue_session[agent->queue_len] = session;
    agent->queue[agent->queue_len++] = copy;
  }
  js_cond_broadcast(&agent->cond);
  js_mutex_unlock(&agent->lock);
}

void qjs_cdp_poll(QJSCDPAgent *agent) {
  if (agent->dead) return;
  enter(agent);
  answer_lost(agent, NULL);
  while (!agent->dead) {
    void *session = NULL, *outer = agent->session;
    js_mutex_lock(&agent->lock);
    char *msg = take_message(agent, &session);
    js_mutex_unlock(&agent->lock);
    if (!msg) break;
    agent->session = session;
    handle_message(agent, msg, strlen(msg));
    agent->session = outer;
    free(msg);
  }
  leave(agent);
}

void qjs_cdp_console_message_in(
    QJSCDPAgent *agent, JSContext *ctx, const char *type, const JSValue *args,
    int count) {
  if (agent->dead || !find_target(agent, ctx)) return;
  enter(agent);
  JS_DupContext(ctx);
  agent->quiet++;
  Json *list = json_array();
  for (int i = 0; i < count; i++)
    json_push(list, to_remote_object(agent, ctx, args[i], NULL));
  agent->quiet--;

  Json *params = json_object();
  json_set_string(params, "type", type ? type : "log");
  json_set(params, "args", list);
  json_set_int(params, "executionContextId", context_id(agent, ctx));
  json_set_int(params, "timestamp", 0);
  send_event(agent, "Runtime.consoleAPICalled", params);
  JS_FreeContext(ctx);
  leave(agent);
}

void qjs_cdp_console_message(
    QJSCDPAgent *agent, const char *type, const JSValue *args, int count) {
  if (agent->ntargets != 0)
    qjs_cdp_console_message_in(agent, agent->targets[0].ctx, type, args, count);
}

void qjs_cdp_script_loaded_in(
    QJSCDPAgent *agent, JSContext *ctx, const char *url, const char *source) {
  if (agent->dead || !find_target(agent, ctx)) return;
  char *u = copy_string(url ? url : "");
  char *t = copy_string(source ? source : "");

  if (!u || !t || !grow(&agent->scripts, agent->nscripts, sizeof(Script))) {
    free(u); /* no memory: the frontend never hears of this script */
    free(t);
    return;
  }
  enter(agent);
  Script script = {agent->nscripts + 1, context_id(agent, ctx), u, t};
  if (agent->patterns || agent->box_anonymous)
    script.boxed = matches_pattern(agent, ctx, u) == 1;
  if (script.boxed) agent->boxing = true;
  agent->scripts[agent->nscripts++] = script;

  if (agent->debugger_enabled) {
    announce_script(agent, &script, true);
    if (!agent->dead) resolve_breakpoints(agent, &script);
  }
  leave(agent);
}

void qjs_cdp_script_loaded(
    QJSCDPAgent *agent, const char *url, const char *source) {
  if (agent->ntargets != 0)
    qjs_cdp_script_loaded_in(agent, agent->targets[0].ctx, url, source);
}

char *qjs_cdp_export_state(QJSCDPAgent *agent) {
  Json *list = json_array();
  for (int i = 0; i < agent->nbps; i++) {
    const Breakpoint *bp = &agent->bps[i];
    Json *e = json_object();
    json_set_int(e, "id", bp->id);
    json_set_string(e, "url", bp->url);
    json_set_int(e, "line", bp->line);
    json_set_int(e, "col", bp->col);
    if (bp->condition) json_set_string(e, "condition", bp->condition);
    json_push(list, e);
  }

  Json *state = json_object();
  json_set_bool(state, "enabled", agent->debugger_enabled);
  json_set_int(state, "pauseOnExceptions", agent->exceptions);
  json_set_int(state, "nextBreakpointId", agent->next_bp_id);
  json_set(state, "breakpoints", list);
  json_set_int(state, "asyncDepth", agent->async_depth);
  json_set_bool(state, "boxAnonymous", agent->box_anonymous);
  if (agent->patterns)
    json_set(state, "boxPatterns", json_copy(agent->patterns));
  char *out = json_print(state, NULL);
  json_free(state);
  return out;
}

void qjs_cdp_import_state(QJSCDPAgent *agent, const char *json) {
  Json *state = json && !agent->dead ? json_parse(json, strlen(json)) : NULL;
  if (!state) return;

  agent->exceptions = json_get_int(state, "pauseOnExceptions", 0) & 3;
  agent->next_bp_id = json_get_int(state, "nextBreakpointId", 0);
  qjs_cdp_set_debugger_enabled(agent, json_get_bool(state, "enabled", false));

  set_async_depth(agent, json_get_int(state, "asyncDepth", 0));
  agent->box_anonymous = json_get_bool(state, "boxAnonymous", false);
  json_free(agent->patterns);
  const Json *boxes = json_get(state, "boxPatterns");
  agent->patterns = boxes ? json_copy(boxes) : NULL;
  update_boxes(agent);

  const Json *list = json_get(state, "breakpoints");
  for (const Json *e = list ? list->first : NULL; e; e = e->next) {
    const char *url = json_get_string(e, "url");
    /* Unresolved again on purpose: the scripts are gone with the old runtime,
       and each one that comes back re-announces the breakpoints it binds. */
    Breakpoint *bp =
        url ? add_breakpoint(agent, url, json_get_string(e, "condition"))
            : NULL;
    if (bp) {
      bp->id = json_get_int(e, "id", 0);
      bp->line = json_get_int(e, "line", 1);
      bp->col = json_get_int(e, "col", 1);
    }
  }
  json_free(state);
}

bool qjs_cdp_debugger_enabled(QJSCDPAgent *agent) {
  return agent->debugger_enabled;
}

void qjs_cdp_set_debugger_enabled(QJSCDPAgent *agent, bool enabled) {
  if (agent->dead) return;
  agent->debugger_enabled = enabled;
  /* Disarmed rather than uninstalled: uninstalling the handler would
     permanently un-instrument everything parsed afterwards. */
  for (int i = 0; i < agent->ntargets; i++)
    JS_SetDebugTraceArmed(agent->targets[i].ctx, enabled);
  watch_exceptions(agent);
}

char *qjs_cdp_capture_stack_trace(QJSCDPAgent *agent, int frames_to_skip) {
  if (agent->ntargets == 0) return NULL;
  JSContext *ctx = agent->targets[0].ctx;
  Json *frames = json_array();
  FrameInfo f;
  int r;

  for (int level = frames_to_skip;
       (r = read_frame(agent, ctx, level, &f)) >= 0; level++) {
    if (r == 0) continue;
    json_push(frames, trace_frame(&f));
    release_frame(ctx, &f);
  }

  Json *trace = json_object();
  json_set(trace, "callFrames", frames);
  Json *before = agent->async_depth ? async_trace(agent) : NULL;
  if (before) json_set(trace, "parent", before);
  char *out = json_print(trace, NULL);
  json_free(trace);
  return out;
}

void qjs_cdp_set_execution_context(QJSCDPAgent *agent, int id) {
  if (agent->ntargets != 0) agent->targets[0].id = id;
}

void qjs_cdp_pause(QJSCDPAgent *agent) {
  js_mutex_lock(&agent->lock);
  agent->pause_pending = true;
  js_mutex_unlock(&agent->lock);
}

void qjs_cdp_set_wait_hook(
    QJSCDPAgent *agent, QJSCDPWaitFunc *wait, void *opaque) {
  agent->wait = wait;
  agent->wait_opaque = opaque;
}
