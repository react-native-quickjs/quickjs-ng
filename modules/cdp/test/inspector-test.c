/*
 * Copyright (c) Ammar Ahmed.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 *
 * Runs the tests that V8 has for its inspector (test/inspector of its
 * repository, which is not part of this one) with the agent of this module.
 *
 *   inspector-test [--root DIR] [--expose-gc] protocol-test.js TEST.js
 *
 * There are two runtimes, each on a thread of its own. The test runs in one,
 * as a frontend, and has the object `utils`. The program that is debugged runs
 * in the other, and has `inspector`, `console` and `setTimeout`. They give each
 * other tasks, which hold texts and no values. v8-tests.py runs all tests and
 * compares what they print.
 */

#include "quickjs-cdp.h"
#ifdef QJS_HAVE_INTL
#include "../../intl/cpp/IntlModuleC.h"
#endif

#include "cutils.h"
#if QJS_EMBED
#include "quickjs-embed.h"
#endif

#include <ctype.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct Runner Runner;
typedef struct Task Task;

struct Task {
  Task *next;
  void (*run)(Runner *r, Task *t);
  bool priority; /* also runs in a nested loop, such as that of a pause */
  bool async;    /* the agent is told of its start and its end */
  bool sync;     /* somebody waits, and the memory is theirs */
  bool module, evaluate, trusted, flag;
  int group, line, col, session;
  char *text, *name, *extra;
  void *handle;
  JSValue func;
  double number;
  JSContext *ctx;
};

typedef struct {
  Task *first, *last;
} Queue;

typedef struct {
  int group;
  JSContext *ctx;
  bool no_codegen;
} Realm;

/* The frontend's end of a session. */
typedef struct {
  int group;
  JSValue func;
} Channel;

typedef struct {
  int id, group;
  QJSCDPSession *session;
} Connected;

struct Runner {
  bool backend;
  JSRuntime *rt;
  js_thread_t thread;
  js_mutex_t lock;
  js_cond_t cond;
  Queue queue, deferred;
  int nested;
  bool ready;
  Realm realms[64];
  int nrealms, last_group;

  QJSCDPAgent *agent;
  Connected sessions[64];
  int nsessions, last_session;
  JSValue id_key, hidden_key, data_key;
  double time;
  bool time_set, log_console, log_depth, interrupt, waits;
  char *memory, *prefix, *console_api;
};

static Runner frontend = {.backend = false}, backend = {.backend = true};
static js_mutex_t done_lock; /* for tasks that somebody waits for */
static js_cond_t done_cond;
static const char *root = "";
static bool expose_gc, natives;
static int stack_kb, memory_mb = 400;
static Runner *runner_of(JSContext *ctx) { return JS_GetRuntimeOpaque(JS_GetRuntime(ctx)); }

static void fail(const char *text) {
  fflush(stdout);
  fprintf(stderr, "inspector-test: %s\n", text);
  _Exit(2);
}

static void *need(void *p) {
  if (!p) fail("no memory");
  return p;
}

static char *copy(const char *s) { return strcpy(need(malloc(strlen(s) + 1)), s); }

/* ---- tasks ---- */

static void put(Queue *q, Task *t) {
  t->next = NULL;
  if (q->last) q->last->next = t;
  else q->first = t;
  q->last = t;
}

static Task *take(Queue *q) {
  Task *t = q->first;
  if (t) {
    q->first = t->next;
    if (!q->first) q->last = NULL;
  }
  return t;
}

static Task *new_task(void (*run)(Runner *, Task *), bool priority) {
  Task *t = need(calloc(1, sizeof(*t)));
  t->run = run;
  t->priority = priority;
  t->func = JS_UNDEFINED;
  return t;
}

static void append(Runner *r, Task *t) {
  js_mutex_lock(&r->lock);
  put(&r->queue, t);
  js_cond_broadcast(&r->cond);
  js_mutex_unlock(&r->lock);
}

/* The next task. In a nested loop the others stay for later. */
static Task *next_task(Runner *r, bool only_priority) {
  Task *t;
  js_mutex_lock(&r->lock);
  for (;;) {
    if (!only_priority && (t = take(&r->deferred))) break;
    if ((t = take(&r->queue))) {
      if (!only_priority || t->priority) break;
      put(&r->deferred, t);
      continue;
    }
    js_cond_wait(&r->cond, &r->lock);
  }
  js_mutex_unlock(&r->lock);
  return t;
}

static void run_sync(Runner *r, Task *t) {
  t->sync = true;
  append(r, t);
  js_mutex_lock(&done_lock);
  while (t->sync) js_cond_wait(&done_cond, &done_lock);
  js_mutex_unlock(&done_lock);
}

static void free_task(Task *t) {
  free(t->text);
  free(t->name);
  free(t->extra);
  free(t);
}

static void run_one(Runner *r, bool only_priority) {
  Task *t = next_task(r, only_priority);
  if (t->async) qjs_cdp_async_task_started(r->agent, t);
  t->run(r, t);
  if (t->async) qjs_cdp_async_task_finished(r->agent, t);
  JS_FreeValueRT(r->rt, t->func);
  if (t->sync) {
    js_mutex_lock(&done_lock);
    t->sync = false;
    js_cond_broadcast(&done_cond);
    js_mutex_unlock(&done_lock);
  } else {
    free_task(t);
  }
}

static void run_loop(Runner *r, bool only_priority) {
  const int number = ++r->nested;
  while (r->nested == number) run_one(r, only_priority);
}

/* ---- running code ---- */

static JSContext *default_realm(Runner *r, int group) {
  for (int i = 0; i < r->nrealms; i++)
    if (r->realms[i].group == group) return r->realms[i].ctx;
  return NULL;
}

static int group_of(Runner *r, JSContext *ctx) {
  for (int i = 0; i < r->nrealms; i++)
    if (r->realms[i].ctx == ctx) return r->realms[i].group;
  return 0;
}

static void report(JSContext *ctx) {
  Runner *r = runner_of(ctx);
  if (!JS_HasException(ctx)) return;
  JSValue e = JS_GetException(ctx);
  if (r->backend) {
    if (!JS_IsUncatchableError(e)) qjs_cdp_exception_thrown(r->agent, ctx, e, false);
  } else {
    const char *s = JS_ToCString(ctx, e);
    JSValue stack = JS_GetPropertyStr(ctx, e, "stack");
    const char *at = JS_ToCString(ctx, stack);
    fflush(stdout);
    fprintf(stderr, "Unhandled exception: %s\n%s\n", s ? s : "", at ? at : "");
    _Exit(0);
  }
  JS_FreeValue(ctx, e);
}

static void run_jobs(Runner *r) {
  JSContext *ctx;
  int n;
  while ((n = JS_ExecutePendingJob(r->rt, &ctx)) != 0)
    if (n < 0) report(ctx);
}

static void finish(Runner *r, JSContext *ctx, JSValue v) {
  if (JS_IsException(v)) report(ctx);
  else JS_FreeValue(ctx, v);
  run_jobs(r);
}

/* V8's own functions, as in %OptimizeFunctionOnNextCall(f). They get names that
   are as long and that the realms have. */
static void rename_natives(char *s) {
  for (; natives && *s; s++)
    if (*s == '%' && s[1] >= 'A' && s[1] <= 'Z' && s[2] >= 'a' && s[2] <= 'z') {
      const char *e = s + 1;
      while (isalnum((unsigned char)*e)) e++;
      if (*e == '(') *s = '$';
    }
}

/* And their own names again where they are printed. */
static void restore_natives(char *s) {
  for (; natives && *s; s++)
    if (*s == '$' && s[1] >= 'A' && s[1] <= 'Z' && s[2] >= 'a' && s[2] <= 'z') {
      const char *e = s + 1;
      while (isalnum((unsigned char)*e)) e++;
      if (*e == '(') *s = '%';
    }
}

static void run_text(Runner *r, Task *t) {
  JSContext *ctx = default_realm(r, t->group);
  JSEvalOptions o = {JS_EVAL_OPTIONS_VERSION, JS_EVAL_TYPE_GLOBAL, t->name ? t->name : "", t->line + 1};
  if (!ctx) return;
  JS_DupContext(ctx);
  if (t->module) o.eval_flags = JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY;
  rename_natives(t->text);
  if (t->col) JS_SetNextScriptColumn(r->rt, t->col + 1);
  JSValue v = JS_Eval2(ctx, t->text, strlen(t->text), &o);
  if (t->module && !JS_IsException(v)) {
    if (t->evaluate) {
      v = JS_EvalFunction(ctx, v);
    } else if (JS_ResolveModule(ctx, v) < 0) {
      JS_FreeValue(ctx, v);
      v = JS_EXCEPTION;
    }
  }
  finish(r, ctx, v);
  JS_FreeContext(ctx);
}

/* The text is the body of a function, whose places are those of the text. */
static void run_wrapped(Runner *r, Task *t) {
  JSContext *ctx = default_realm(r, t->group);
  static const char start[] = "(function () {", end[] = "\n})";
  if (!ctx) return;
  char *text = need(malloc(strlen(t->text) + sizeof(start) + sizeof(end)));
  sprintf(text, "%s%s%s", start, t->text, end);
  JSEvalOptions o = {JS_EVAL_OPTIONS_VERSION, JS_EVAL_TYPE_GLOBAL, t->name, 1};
  JSValue f = JS_Eval2(ctx, text, strlen(text), &o);
  free(text);
  finish(r, ctx, JS_IsException(f) ? f : JS_Call(ctx, f, JS_UNDEFINED, 0, NULL));
  JS_FreeValue(ctx, f);
}

static void run_function(Runner *r, Task *t) {
  JSContext *ctx = t->ctx ? t->ctx : default_realm(r, t->group);
  if (!ctx) return;
  JSValue global = JS_GetGlobalObject(ctx);
  finish(r, ctx, JS_Call(ctx, t->func, global, 0, NULL));
  JS_FreeValue(ctx, global);
}

static void run_message_to_frontend(Runner *r, Task *t) {
  Channel *c = t->handle;
  JSContext *ctx = default_realm(r, c->group);
  JSValue text = JS_NewString(ctx, t->text), global = JS_GetGlobalObject(ctx);
  finish(r, ctx, JS_Call(ctx, c->func, global, 1, (JSValueConst *)&text));
  JS_FreeValue(ctx, text);
  JS_FreeValue(ctx, global);
}

/* ---- the agent's client ---- */

static void send_to_frontend(void *opaque, void *handle, const char *json, size_t len) {
  Task *t = new_task(run_message_to_frontend, false);
  (void)opaque;
  t->handle = handle;
  t->text = need(malloc(len + 1));
  memcpy(t->text, json, len);
  t->text[len] = 0;
  append(&frontend, t);
}

static JSContext *client_default_context(void *opaque, int group) {
  return default_realm(opaque, group);
}

static bool client_inspectable(void *opaque, JSContext *ctx, JSValueConst v) {
  Runner *r = opaque;
  JSAtom key = JS_ValueToAtom(ctx, r->hidden_key);
  const int has = JS_GetOwnProperty(ctx, NULL, v, key);
  JS_FreeAtom(ctx, key);
  return has <= 0;
}

static char *client_exception_data(void *opaque, JSContext *ctx, JSValueConst e) {
  Runner *r = opaque;
  char *text = NULL;
  if (!JS_IsObject(e)) return NULL;
  JSAtom key = JS_ValueToAtom(ctx, r->data_key);
  JSPropertyDescriptor d;
  if (JS_GetOwnProperty(ctx, &d, e, key) > 0) {
    JSValue s = JS_JSONStringify(ctx, d.value, JS_UNDEFINED, JS_UNDEFINED);
    const char *p = JS_ToCString(ctx, s);
    text = copy(p);
    JS_FreeCString(ctx, p);
    JS_FreeValue(ctx, s);
    JS_FreeValue(ctx, d.value);
    JS_FreeValue(ctx, d.getter);
    JS_FreeValue(ctx, d.setter);
  }
  JS_FreeAtom(ctx, key);
  return text;
}

static double client_now(void *opaque) {
  Runner *r = opaque;
  struct timespec now;
  if (r->time_set) return r->time;
  timespec_get(&now, TIME_UTC);
  return now.tv_sec * 1e3 + now.tv_nsec / 1e6;
}

static JSValue client_memory(void *opaque, JSContext *ctx) {
  Runner *r = opaque;
  return r->memory ? JS_ParseJSON(ctx, r->memory, strlen(r->memory), "") : JS_UNDEFINED;
}

static void client_console(
    void *opaque, JSContext *ctx, const char *type, const char *text,
    const char *url, int line, int column) {
  Runner *r = opaque;
  const char *level = "log";
  (void)ctx;
  if (!r->log_console) return;
  if (!strcmp(type, "debug") || !strcmp(type, "count") || !strcmp(type, "timeEnd")) level = "debug";
  else if (!strcmp(type, "info") || !strcmp(type, "trace")) level = "info";
  else if (!strcmp(type, "error") || !strcmp(type, "assert")) level = "error";
  else if (!strcmp(type, "warning")) level = "warning";
  printf("%s: %s (%s:%d:%d)", level, text, url, line, column);
  JSDebugFrameInfo f;
  for (int i = 0; JS_GetFrameInfoAtLevel(ctx, i, &f) == 0; i++) {
    if (f.is_native) continue;
    JSValue v = JS_GetDebugFrameName(ctx, i);
    const char *name = JS_IsString(v) ? JS_ToCString(ctx, v) : NULL;
    const char *file = f.filename ? JS_AtomToCString(ctx, f.filename) : NULL, *url = file ? NULL : qjs_cdp_script_url(r->agent, f.script_id);
    printf("\n    at %s (%s:%d:%d)", name && *name && *name != '<' ? name : "(anonymous function)", file ? file : url ? url : "", f.line, f.col);
    JS_FreeCString(ctx, name);
    JS_FreeCString(ctx, file);
    JS_FreeValue(ctx, v);
  }
  printf("\n");
}

/* Only an engine with the interface for hosts can refuse eval(). */
static JSValue allow_codegen(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv) {
  Runner *r = runner_of(ctx);
  (void)self;
  for (int i = 0; i < r->nrealms; i++)
    if (r->realms[i].ctx == ctx) r->realms[i].no_codegen = argc < 1 || !JS_ToBool(ctx, argv[0]);
  return JS_UNDEFINED;
}
#if QJS_EMBED
static int may_codegen(JSContext *ctx, JSValueConst source, bool code_like, JSValue *replacement, void *opaque) {
  Runner *r = opaque;
  (void)source, (void)code_like, (void)replacement;
  for (int i = 0; i < r->nrealms; i++)
    if (r->realms[i].ctx == ctx) return !r->realms[i].no_codegen;
  return 1;
}
#endif

static JSValue nothing(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv) {
  (void)ctx, (void)self, (void)argc, (void)argv;
  return JS_UNDEFINED;
}

static void client_command_line_api(void *opaque, JSContext *ctx, JSValueConst api) {
  Runner *r = opaque;
  JS_SetPropertyStr(ctx, api, "monitorEvents", JS_NewCFunction(ctx, nothing, "monitorEvents", 0));
  JS_SetPropertyStr(ctx, api, "unmonitorEvents", JS_NewCFunction(ctx, nothing, "unmonitorEvents", 0));
  if (r->console_api) {
    JSEvalOptions o = {JS_EVAL_OPTIONS_VERSION, JS_EVAL_TYPE_GLOBAL, "internal-console-api", 1};
    JSValue v = JS_Eval2(ctx, r->console_api, strlen(r->console_api), &o);
    if (JS_IsException(v)) fail("the additional console API does not run");
    JS_FreeValue(ctx, v);
  }
}

static void client_run_if_waiting(void *opaque, int group) {
  Runner *r = opaque;
  (void)group;
  if (r->nested > 1) r->nested--;
}

static char *client_url(void *opaque, const char *name) {
  Runner *r = opaque;
  if (!r->prefix) return NULL;
  char *s = need(malloc(strlen(r->prefix) + strlen(name) + 1));
  return strcat(strcpy(s, r->prefix), name);
}

static void client_depth(void *opaque, int depth) {
  Runner *r = opaque;
  if (r->log_depth) printf("maxAsyncCallStackDepthChanged: %d\n", depth);
}

static void client_interrupt(void *opaque) {
  Runner *r = opaque;
  js_mutex_lock(&r->lock);
  const bool asked = r->interrupt;
  r->interrupt = false;
  js_mutex_unlock(&r->lock);
  if (asked) run_loop(r, true);
}

static void wait_paused(void *opaque, bool paused) {
  if (paused) run_one(opaque, true);
}

static void on_rejection(
    JSContext *ctx, JSValueConst promise, JSValueConst reason, bool handled,
    void *opaque) {
  Runner *r = opaque;
  JSAtom key = JS_ValueToAtom(ctx, r->id_key);
  if (handled) {
    JSPropertyDescriptor d;
    int32_t id = 0;
    if (JS_GetOwnProperty(ctx, &d, promise, key) > 0) {
      JS_ToInt32(ctx, &id, d.value);
      qjs_cdp_exception_revoked(r->agent, ctx, id, "Handler added to rejected promise");
    }
  } else {
    const int id = qjs_cdp_exception_thrown(r->agent, ctx, reason, false);
    if (id) JS_DefinePropertyValue(ctx, promise, key, JS_NewInt32(ctx, id), 0);
  }
  JS_FreeAtom(ctx, key);
}

static char *module_name(JSContext *ctx, const char *base, const char *name, void *opaque) {
  (void)base, (void)opaque;
  return js_strdup(ctx, name);
}

static JSModuleDef *no_module(JSContext *ctx, const char *name, void *opaque) {
  (void)opaque;
  JSValue e = JS_NewError(ctx);
  char *text = need(malloc(strlen(name) + 40));
  sprintf(text, "Failed to resolve module: %s", name);
  JS_DefinePropertyValueStr(ctx, e, "message", JS_NewString(ctx, text), JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
  free(text);
  JS_Throw(ctx, e);
  return NULL;
}

/* ---- arguments ---- */

static char *text_arg(JSContext *ctx, JSValueConst v) {
  const char *s = JS_ToCString(ctx, v);
  if (!s) fail("an argument should be a string");
  char *c = copy(s);
  JS_FreeCString(ctx, s);
  return c;
}

static int int_arg(JSContext *ctx, JSValueConst v) {
  int32_t n = 0;
  if (!JS_IsNumber(v)) fail("an argument should be a number");
  JS_ToInt32(ctx, &n, v);
  return n;
}

#define ARG(i) ((i) < argc ? argv[i] : (JSValueConst)JS_UNDEFINED)
#define FUNCTION(name) \
  static JSValue name(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
#define UNUSED (void)self, (void)argc, (void)argv, (void)ctx

/* ---- the realms ---- */

static JSContext *new_realm(Runner *r, int group, const char *name);

FUNCTION(global_gc) {
  UNUSED;
  JS_RunGC(JS_GetRuntime(ctx));
  return JS_UNDEFINED;
}

FUNCTION(checkpoint) {
  UNUSED;
  run_jobs(runner_of(ctx));
  return JS_UNDEFINED;
}

static JSValue call_job(JSContext *ctx, int argc, JSValueConst *argv) {
  (void)argc;
  return JS_Call(ctx, argv[0], JS_UNDEFINED, 0, NULL);
}

FUNCTION(enqueue) {
  UNUSED;
  JSValueConst f = ARG(0);
  JS_EnqueueJob(ctx, call_job, 1, &f);
  return JS_UNDEFINED;
}

FUNCTION(string_max) {
  UNUSED;
  return JS_NewInt32(ctx, (1 << 29) - 24);
}

FUNCTION(schedule_break) {
  Runner *r = runner_of(ctx);
  UNUSED;
  for (int i = 0; i < r->nsessions; i++) qjs_cdp_schedule_pause(r->sessions[i].session, "other", NULL);
  return JS_UNDEFINED;
}

FUNCTION(set_timeout) {
  Runner *r = runner_of(ctx);
  double ms = 1;
  UNUSED;
  if (argc != 2 || !JS_IsNumber(argv[1]) || JS_ToFloat64(ctx, &ms, argv[1]) || ms != 0) return JS_UNDEFINED;
  if (!JS_IsFunction(ctx, argv[0]) && !JS_IsString(argv[0])) return JS_UNDEFINED;
  Task *t = new_task(JS_IsString(argv[0]) ? run_text : run_function, false);
  t->group = group_of(r, ctx);
  if (JS_IsString(argv[0])) t->text = text_arg(ctx, argv[0]);
  else t->func = JS_DupValue(ctx, argv[0]);
  t->async = true;
  qjs_cdp_async_task_scheduled(r->agent, ctx, "setTimeout", t, false);
  append(r, t);
  return JS_UNDEFINED;
}

/* ---- `inspector` ---- */

static QJSCDPSession *session_of(Runner *r, int id) {
  for (int i = 0; i < r->nsessions; i++)
    if (r->sessions[i].id == id) return r->sessions[i].session;
  return NULL;
}

/* The sessions of a group at this moment. */
static int sessions_of(Runner *r, int group, int *ids) {
  int n = 0;
  for (int i = 0; i < r->nsessions; i++)
    if (r->sessions[i].group == group) ids[n++] = r->sessions[i].id;
  return n;
}

static char *disconnect(Runner *r, int id) {
  for (int i = 0; i < r->nsessions; i++)
    if (r->sessions[i].id == id) {
      QJSCDPSession *s = r->sessions[i].session;
      memmove(r->sessions + i, r->sessions + i + 1, sizeof(Connected) * (size_t)(--r->nsessions - i));
      char *state = qjs_cdp_session_state(s);
      qjs_cdp_disconnect(s);
      return state;
    }
  return copy("");
}

static void fire_created(Runner *r, JSContext *ctx, int group, const char *name) {
  QJSCDPContextInfo info = {0, group, name, "", NULL};
  /* V8 has made a script of its own by now, and some tests print the ids of theirs. The agent does not know the context yet, so it shows no script. */
  JS_FreeValue(ctx, JS_Eval(ctx, "", 0, "", JS_EVAL_TYPE_GLOBAL));
  if (!qjs_cdp_context_created(r->agent, ctx, &info)) fail("the agent does not take a context");
}

FUNCTION(context_created) {
  UNUSED;
  fire_created(runner_of(ctx), ctx, group_of(runner_of(ctx), ctx), "");
  return JS_UNDEFINED;
}

FUNCTION(context_destroyed) {
  UNUSED;
  qjs_cdp_remove_context(runner_of(ctx)->agent, ctx);
  return JS_UNDEFINED;
}

FUNCTION(free_realm) {
  Runner *r = runner_of(ctx);
  UNUSED;
  for (int i = 0; i < r->nrealms; i++)
    if (r->realms[i].ctx == ctx) {
      memmove(r->realms + i, r->realms + i + 1, sizeof(Realm) * (size_t)(--r->nrealms - i));
      qjs_cdp_remove_context(r->agent, ctx);
      JS_FreeContext(ctx); /* what runs in it holds it */
      break;
    }
  return JS_UNDEFINED;
}

FUNCTION(add_inspected) {
  UNUSED;
  QJSCDPSession *s = session_of(runner_of(ctx), int_arg(ctx, ARG(0)));
  if (s) qjs_cdp_add_inspected(s, ctx, ARG(1));
  return JS_UNDEFINED;
}

FUNCTION(max_async_stacks) {
  UNUSED;
  qjs_cdp_set_max_async_stacks(runner_of(ctx)->agent, int_arg(ctx, ARG(0)));
  return JS_UNDEFINED;
}

FUNCTION(dump_async_stacks) {
  UNUSED;
  int stacks, tasks, recurring;
  qjs_cdp_count_async_stacks(runner_of(ctx)->agent, &stacks, &tasks, &recurring);
  printf("Async stacks count: %d\nScheduled async tasks: %d\nRecurring async tasks: %d\n\n", stacks, tasks, recurring);
  return JS_UNDEFINED;
}

FUNCTION(break_program) {
  Runner *r = runner_of(ctx);
  int ids[64];
  UNUSED;
  char *reason = text_arg(ctx, ARG(0)), *details = text_arg(ctx, ARG(1));
  const int n = sessions_of(r, group_of(r, ctx), ids);
  for (int i = 0; i < n; i++) {
    QJSCDPSession *s = session_of(r, ids[i]);
    if (s) qjs_cdp_break_program(s, ctx, reason, details);
  }
  free(reason);
  free(details);
  return JS_UNDEFINED;
}

static void schedule_pause(Runner *r, int group, const char *reason, const char *details) {
  int ids[64];
  const int n = sessions_of(r, group, ids);
  for (int i = 0; i < n; i++) qjs_cdp_schedule_pause(session_of(r, ids[i]), reason, details);
}

static void cancel_pause(Runner *r, int group) {
  int ids[64];
  const int n = sessions_of(r, group, ids);
  for (int i = 0; i < n; i++) qjs_cdp_cancel_pause(session_of(r, ids[i]));
}

FUNCTION(call_with_break) {
  Runner *r = runner_of(ctx);
  UNUSED;
  char *reason = text_arg(ctx, ARG(1)), *details = text_arg(ctx, ARG(2));
  const int group = group_of(r, ctx);
  schedule_pause(r, group, reason, details);
  JSValue global = JS_GetGlobalObject(ctx), v = JS_Call(ctx, ARG(0), global, 0, NULL);
  JS_FreeValue(ctx, global);
  cancel_pause(r, group);
  free(reason);
  free(details);
  if (JS_IsException(v)) return v;
  JS_FreeValue(ctx, v);
  return JS_UNDEFINED;
}

FUNCTION(plain_object) {
  UNUSED;
  return JS_NewObject(ctx);
}

FUNCTION(hide_object) {
  UNUSED;
  JSAtom key = JS_ValueToAtom(ctx, runner_of(ctx)->hidden_key);
  JS_DefinePropertyValue(ctx, ARG(0), key, JS_TRUE, 0);
  JS_FreeAtom(ctx, key);
  return JS_UNDEFINED;
}

static JSValue plain_error(JSContext *ctx, const char *text) {
  JSValue e = JS_NewError(ctx);
  JS_DefinePropertyValueStr(ctx, e, "message", JS_NewString(ctx, text), JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
  return JS_Throw(ctx, e);
}
FUNCTION(getter_called) { UNUSED; return plain_error(ctx, "Getter is called"); }
FUNCTION(setter_called) { UNUSED; return plain_error(ctx, "Setter is called"); }

FUNCTION(object_with_accessor) {
  UNUSED;
  JSValue o = JS_NewObject(ctx);
  JSAtom name = JS_ValueToAtom(ctx, ARG(0));
  JS_DefinePropertyGetSet(
      ctx, o, name, JS_NewCFunction(ctx, getter_called, "", 0),
      JS_NewCFunction(ctx, setter_called, "", 1),
      JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
  JS_FreeAtom(ctx, name);
  return o;
}

FUNCTION(store_stack) {
  UNUSED;
  char *what = text_arg(ctx, ARG(0));
  const QJSCDPStackId id = qjs_cdp_store_stack(runner_of(ctx)->agent, ctx, what);
  free(what);
  return JS_NewArrayBufferCopy(ctx, (const uint8_t *)&id, sizeof(id));
}

static const QJSCDPStackId *stack_id(JSContext *ctx, JSValueConst v) {
  size_t n;
  uint8_t *p = JS_GetArrayBuffer(ctx, &n, v);
  if (!p || n != sizeof(QJSCDPStackId)) fail("this is not the id of a stack");
  return (const QJSCDPStackId *)p;
}

FUNCTION(external_started) {
  UNUSED;
  qjs_cdp_external_task_started(runner_of(ctx)->agent, stack_id(ctx, ARG(0)));
  return JS_UNDEFINED;
}

FUNCTION(external_finished) {
  UNUSED;
  qjs_cdp_external_task_finished(runner_of(ctx)->agent, stack_id(ctx, ARG(0)));
  return JS_UNDEFINED;
}

FUNCTION(schedule_with_stack) {
  Runner *r = runner_of(ctx);
  UNUSED;
  char *name = text_arg(ctx, ARG(1));
  Task *t = new_task(run_function, false);
  t->group = group_of(r, ctx);
  t->func = JS_DupValue(ctx, ARG(0));
  t->async = true;
  qjs_cdp_async_task_scheduled(r->agent, JS_ToBool(ctx, ARG(2)) ? NULL : ctx, name, t, false);
  free(name);
  append(r, t);
  return JS_UNDEFINED;
}

FUNCTION(set_prefix) {
  Runner *r = runner_of(ctx);
  UNUSED;
  free(r->prefix);
  r->prefix = text_arg(ctx, ARG(0));
  return JS_UNDEFINED;
}

FUNCTION(exception_with_data) {
  Runner *r = runner_of(ctx);
  UNUSED;
  JSValue e = JS_NewError(ctx), data = JS_NewObject(ctx);
  JSAtom name = JS_ValueToAtom(ctx, ARG(1)), key = JS_ValueToAtom(ctx, r->data_key);
  JS_DefinePropertyValueStr(ctx, e, "message", JS_DupValue(ctx, ARG(0)), JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
  JS_DefinePropertyValue(ctx, data, name, JS_DupValue(ctx, ARG(2)), JS_PROP_C_W_E);
  JS_DefinePropertyValue(ctx, e, key, data, 0);
  JS_FreeAtom(ctx, name);
  JS_FreeAtom(ctx, key);
  return e;
}

FUNCTION(call_back) {
  UNUSED;
  return JS_Call(ctx, ARG(0), JS_UNDEFINED, 0, NULL);
}

FUNCTION(call_with) {
  UNUSED;
  return JS_Call(ctx, ARG(0), ARG(1), argc > 2 ? argc - 2 : 0, argv + 2);
}

FUNCTION(nested_loop) {
  UNUSED;
  run_loop(runner_of(ctx), true);
  return JS_UNDEFINED;
}

FUNCTION(disconnect_here) {
  UNUSED;
  free(disconnect(runner_of(ctx), int_arg(ctx, ARG(0))));
  return JS_UNDEFINED;
}

/* ---- `utils` ---- */

FUNCTION(print) {
  UNUSED;
  for (int i = 0; i < argc; i++) {
    size_t n;
    JSValue shown = JS_IsSymbol(argv[i]) ? JS_GetPropertyStr(ctx, argv[i], "description") : JS_DupValue(ctx, argv[i]);
    const char *s = JS_ToCStringLen(ctx, &n, shown);
    JS_FreeValue(ctx, shown);
    if (!s) return JS_EXCEPTION;
    if (i) putchar(' ');
    if (natives && strlen(s) == n) {
      char *own = copy(s);
      restore_natives(own);
      fwrite(own, 1, n, stdout);
      free(own);
    } else {
      fwrite(s, 1, n, stdout);
    }
    JS_FreeCString(ctx, s);
  }
  putchar('\n');
  fflush(stdout);
  return JS_UNDEFINED;
}

FUNCTION(quit) {
  UNUSED;
  fflush(stdout);
  fflush(stderr);
  _Exit(0);
}

FUNCTION(set_locale) {
  UNUSED;
  char *name = text_arg(ctx, ARG(0));
  setlocale(LC_NUMERIC, name);
  free(name);
  return JS_UNDEFINED;
}

static char *read_file(const char *name) {
  char *path = need(malloc(strlen(root) + strlen(name) + 2));
  sprintf(path, "%s%s%s", *name == '/' ? "" : root, *name == '/' || !*root ? "" : "/", name);
  FILE *f = fopen(path, "rb");
  free(path);
  if (!f) return NULL;
  fseek(f, 0, SEEK_END);
  const long n = ftell(f);
  rewind(f);
  char *s = need(malloc((size_t)n + 1));
  s[fread(s, 1, (size_t)n, f)] = 0;
  fclose(f);
  return s;
}

FUNCTION(read_text) {
  UNUSED;
  char *name = text_arg(ctx, ARG(0)), *s = read_file(name);
  free(name);
  if (!s) return plain_error(ctx, "Error reading file");
  JSValue v = JS_NewString(ctx, s);
  free(s);
  return v;
}

FUNCTION(load_file) {
  UNUSED;
  char *name = text_arg(ctx, ARG(0)), *s = read_file(name);
  free(name);
  if (!s) return plain_error(ctx, "Error reading file");
  JSValue v = JS_Eval(ctx, s, strlen(s), "", JS_EVAL_TYPE_GLOBAL);
  free(s);
  if (JS_IsException(v)) return v;
  JS_FreeValue(ctx, v);
  return JS_UNDEFINED;
}

FUNCTION(compile_and_run) {
  UNUSED;
  Task *t = new_task(run_text, false);
  t->group = int_arg(ctx, ARG(0));
  t->text = text_arg(ctx, ARG(1));
  t->name = text_arg(ctx, ARG(2));
  t->line = int_arg(ctx, ARG(3));
  t->col = int_arg(ctx, ARG(4));
  t->module = JS_ToBool(ctx, ARG(5));
  t->evaluate = JS_ToBool(ctx, ARG(6));
  append(&backend, t);
  return JS_UNDEFINED;
}

FUNCTION(compile_wrapped) {
  UNUSED;
  Task *t = new_task(run_wrapped, false);
  t->group = int_arg(ctx, ARG(0));
  t->text = text_arg(ctx, ARG(1));
  t->name = text_arg(ctx, ARG(2));
  append(&backend, t);
  return JS_UNDEFINED;
}

/* Tasks that change the backend while the frontend waits. */
enum { SET_TIME, SET_MEMORY, SET_LOG, SET_LOG_DEPTH, SET_CONSOLE_API, PAUSE, CANCEL, STOP, NEW_GROUP, NEW_REALM, RESET, CONNECT, DISCONNECT };

static void do_control(Runner *r, Task *t) {
  switch (t->line) {
    case SET_TIME: r->time = t->number; r->time_set = true; break;
    case SET_MEMORY: free(r->memory); r->memory = t->text; t->text = NULL; break;
    case SET_LOG: r->log_console = t->flag; break;
    case SET_LOG_DEPTH: r->log_depth = t->flag; break;
    case SET_CONSOLE_API: free(r->console_api); r->console_api = t->text; t->text = NULL; break;
    case PAUSE: schedule_pause(r, t->group, t->text, t->name); break;
    case CANCEL: cancel_pause(r, t->group); break;
    case STOP: {
      QJSCDPSession *s = session_of(r, t->session);
      if (s) qjs_cdp_stop(s);
      break;
    }
    case NEW_GROUP: t->group = ++r->last_group; new_realm(r, t->group, ""); break;
    case NEW_REALM: new_realm(r, t->group, t->name); break;
    case RESET: qjs_cdp_reset_group(r->agent, t->group); break;
    case CONNECT: {
      if (r->nsessions == 64) fail("too many sessions");
      Connected *c = &r->sessions[r->nsessions++];
      c->id = t->session = ++r->last_session;
      c->group = t->group;
      c->session = need(qjs_cdp_connect(r->agent, t->group, t->handle, t->text, t->trusted));
      if (r->waits) qjs_cdp_wait_for(c->session);
      JSContext *ctx = default_realm(r, t->group);
      if (t->extra && ctx) {
        JSValue list = JS_ParseJSON(ctx, t->extra, strlen(t->extra), "");
        int64_t n = 0;
        JS_GetLength(ctx, list, &n);
        for (int64_t i = 0; i < n; i++) {
          static const char *const names[] = {"breakpointId", "selector", "condition", "lineNumber", "columnNumber", "selectorType"};
          JSValue b = JS_GetPropertyInt64(ctx, list, i), v[6];
          for (int k = 0; k < 6; k++) v[k] = JS_GetPropertyStr(ctx, b, names[k]);
          char *id = text_arg(ctx, v[0]), *selector = text_arg(ctx, v[1]);
          char *condition = JS_IsString(v[2]) ? text_arg(ctx, v[2]) : NULL;
          qjs_cdp_add_url_breakpoint(
              c->session, id, int_arg(ctx, v[5]) + 1, selector, int_arg(ctx, v[3]),
              JS_IsNumber(v[4]) ? int_arg(ctx, v[4]) : 0, condition);
          free(id);
          free(selector);
          free(condition);
          for (int k = 0; k < 6; k++) JS_FreeValue(ctx, v[k]);
          JS_FreeValue(ctx, b);
        }
        JS_FreeValue(ctx, list);
      }
      break;
    }
    case DISCONNECT: free(t->text); t->text = disconnect(r, t->session); break;
  }
}

static Task *control(int what) {
  Task *t = new_task(do_control, true);
  t->line = what;
  return t;
}

static JSValue done(JSContext *ctx, Task *t) {
  (void)ctx;
  run_sync(&backend, t);
  free_task(t);
  return JS_UNDEFINED;
}

FUNCTION(set_time) {
  UNUSED;
  Task *t = control(SET_TIME);
  JS_ToFloat64(ctx, &t->number, ARG(0));
  return done(ctx, t);
}

FUNCTION(set_memory) {
  UNUSED;
  Task *t = control(SET_MEMORY);
  JSValue s = JS_JSONStringify(ctx, ARG(0), JS_UNDEFINED, JS_UNDEFINED);
  if (JS_IsString(s)) t->text = text_arg(ctx, s);
  JS_FreeValue(ctx, s);
  return done(ctx, t);
}

FUNCTION(set_log) {
  UNUSED;
  Task *t = control(SET_LOG);
  t->flag = JS_ToBool(ctx, ARG(0));
  return done(ctx, t);
}

FUNCTION(set_log_depth) {
  UNUSED;
  Task *t = control(SET_LOG_DEPTH);
  t->flag = JS_ToBool(ctx, ARG(0));
  return done(ctx, t);
}

FUNCTION(set_console_api) {
  UNUSED;
  Task *t = control(SET_CONSOLE_API);
  t->text = text_arg(ctx, ARG(0));
  return done(ctx, t);
}

FUNCTION(pause_next) {
  UNUSED;
  Task *t = control(PAUSE);
  t->group = int_arg(ctx, ARG(0));
  t->text = text_arg(ctx, ARG(1));
  t->name = text_arg(ctx, ARG(2));
  return done(ctx, t);
}

FUNCTION(cancel_next) {
  UNUSED;
  Task *t = control(CANCEL);
  t->group = int_arg(ctx, ARG(0));
  return done(ctx, t);
}

FUNCTION(stop_session) {
  UNUSED;
  Task *t = control(STOP);
  t->session = int_arg(ctx, ARG(0));
  return done(ctx, t);
}

FUNCTION(new_group) {
  UNUSED;
  Task *t = control(NEW_GROUP);
  run_sync(&backend, t);
  const int id = t->group;
  free_task(t);
  return JS_NewInt32(ctx, id);
}

FUNCTION(new_context) {
  UNUSED;
  Task *t = control(NEW_REALM);
  t->group = int_arg(ctx, ARG(0));
  t->name = text_arg(ctx, ARG(1));
  return done(ctx, t);
}

FUNCTION(reset_group) {
  UNUSED;
  Task *t = control(RESET);
  t->group = int_arg(ctx, ARG(0));
  return done(ctx, t);
}

FUNCTION(connect_session) {
  UNUSED;
  Task *t = control(CONNECT);
  Channel *c = need(calloc(1, sizeof(*c))); /* messages may still be on their way when it ends */
  c->group = group_of(&frontend, ctx);
  c->func = JS_DupValue(ctx, ARG(2));
  t->group = int_arg(ctx, ARG(0));
  t->text = text_arg(ctx, ARG(1));
  t->handle = c;
  t->trusted = JS_IsBool(ARG(3)) ? JS_ToBool(ctx, ARG(3)) : true;
  if (JS_IsObject(ARG(4))) {
    JSValue list = JS_GetPropertyStr(ctx, ARG(4), "urlBreakpoints");
    JSValue s = JS_JSONStringify(ctx, list, JS_UNDEFINED, JS_UNDEFINED);
    if (JS_IsString(s)) t->extra = text_arg(ctx, s);
    JS_FreeValue(ctx, s);
    JS_FreeValue(ctx, list);
  }
  run_sync(&backend, t);
  const int id = t->session;
  free_task(t);
  return JS_NewInt32(ctx, id);
}

FUNCTION(disconnect_session) {
  UNUSED;
  Task *t = control(DISCONNECT);
  t->session = int_arg(ctx, ARG(0));
  run_sync(&backend, t);
  JSValue v = JS_NewString(ctx, t->text ? t->text : "");
  free_task(t);
  return v;
}

static void run_dispatch(Runner *r, Task *t) {
  QJSCDPSession *s = session_of(r, t->session);
  if (s) qjs_cdp_dispatch(s, t->text, strlen(t->text));
}

FUNCTION(send_to_backend) {
  UNUSED;
  Task *t = new_task(run_dispatch, true);
  t->session = int_arg(ctx, ARG(0));
  t->text = text_arg(ctx, ARG(1));
  append(&backend, t);
  return JS_UNDEFINED;
}

FUNCTION(interrupt) {
  UNUSED;
  js_mutex_lock(&backend.lock);
  backend.interrupt = true;
  js_mutex_unlock(&backend.lock);
  JS_RequestDebugInterrupt(backend.rt);
  return JS_UNDEFINED;
}

static void run_wait(Runner *r, Task *t) {
  Task *answer = t->handle;
  r->waits = true;
  run_loop(r, true);
  r->waits = false;
  append(&frontend, answer);
}

FUNCTION(wait_for_debugger) {
  UNUSED;
  Task *t = new_task(run_wait, true), *answer = new_task(run_function, true);
  t->group = int_arg(ctx, ARG(0));
  answer->func = JS_DupValue(ctx, ARG(1));
  answer->ctx = ctx;
  t->handle = answer;
  append(&backend, t);
  return JS_UNDEFINED;
}

/* What tests ask V8 itself about the scopes of a generator that waits. */
FUNCTION(generator_scopes) {
  UNUSED;
  JSDebugScope *scopes;
  const int n = JS_GetDebugScopes(ctx, -1, ARG(0), &scopes);
  if (n < 0) return JS_EXCEPTION;
  JS_FreeDebugScopes(ctx, scopes, n);
  return JS_NewInt32(ctx, n);
}

FUNCTION(generator_scope) {
  UNUSED;
  static const char *const kinds[] = {"global", "local", "with", "closure", "catch", "block", "script", "eval", "module"};
  JSDebugScope *scopes;
  const int n = JS_GetDebugScopes(ctx, -1, ARG(0), &scopes), i = int_arg(ctx, ARG(1));
  if (n < 0) return JS_EXCEPTION;
  JSValue v = JS_UNDEFINED;
  if (i >= 0 && i < n) {
    int kind = 0;
    while (kind < (int)countof(kinds) && strcmp(kinds[kind], scopes[i].kind) != 0) kind++;
    v = JS_NewArray(ctx);
    JS_SetPropertyUint32(ctx, v, 0, JS_NewInt32(ctx, kind));
    JS_SetPropertyUint32(ctx, v, 1, JS_DupValue(ctx, scopes[i].object));
  }
  JS_FreeDebugScopes(ctx, scopes, n);
  return v;
}

FUNCTION(set_generator_variable) {
  UNUSED;
  char *name = text_arg(ctx, ARG(2));
  const int r = JS_SetDebugScopeVariable(ctx, -1, ARG(0), int_arg(ctx, ARG(1)), name, JS_DupValue(ctx, ARG(3)));
  free(name);
  return JS_NewBool(ctx, r == 0);
}

/* ---- setting up ---- */

typedef struct {
  const char *name;
  JSCFunction *func;
} Named;

static const Named kInspector[] = {
    {"fireContextCreated", context_created}, {"fireContextDestroyed", context_destroyed}, {"freeContext", free_realm},
    {"addInspectedObject", add_inspected}, {"setMaxAsyncTaskStacks", max_async_stacks},
    {"dumpAsyncTaskStacksStateForTest", dump_async_stacks}, {"breakProgram", break_program},
    {"createObjectWithStrictCheck", plain_object}, {"callWithScheduledBreak", call_with_break},
    {"markObjectAsNotInspectable", hide_object}, {"createObjectWithNativeDataProperty", object_with_accessor},
    {"storeCurrentStackTrace", store_stack}, {"externalAsyncTaskStarted", external_started},
    {"externalAsyncTaskFinished", external_finished}, {"scheduleWithAsyncStack", schedule_with_stack},
    {"setAllowCodeGenerationFromStrings", allow_codegen}, {"setResourceNamePrefix", set_prefix},
    {"newExceptionWithMetaData", exception_with_data}, {"callbackForTests", call_back},
    {"runNestedMessageLoop", nested_loop}, {"disconnectSession", disconnect_here},
};

/* The tests assert things that nobody looks at. */
static const Named kFrontendConsole[] = {{"assert", nothing}, {"log", nothing}, {"error", nothing}};

static const Named kUtils[] = {
    {"print", print}, {"quit", quit}, {"setlocale", set_locale}, {"read", read_text}, {"load", load_file},
    {"compileAndRunWithOrigin", compile_and_run}, {"compileAndRunWrapped", compile_wrapped},
    {"setCurrentTimeMSForTest", set_time}, {"setMemoryInfoForTest", set_memory},
    {"schedulePauseOnNextStatement", pause_next}, {"cancelPauseOnNextStatement", cancel_next}, {"stop", stop_session},
    {"setLogConsoleApiMessageCalls", set_log}, {"setLogMaxAsyncCallStackDepthChanged", set_log_depth},
    {"setAdditionalConsoleApi", set_console_api}, {"createContextGroup", new_group}, {"createContext", new_context},
    {"resetContextGroup", reset_group}, {"connectSession", connect_session}, {"disconnectSession", disconnect_session},
    {"sendMessageToBackend", send_to_backend}, {"interruptForMessages", interrupt}, {"waitForDebugger", wait_for_debugger},
};

static void add_object(JSContext *ctx, JSValueConst global, const char *name, const Named *list, size_t n) {
  JSValue o = JS_NewObject(ctx);
  for (size_t i = 0; i < n; i++) {
    JSValue f = JS_NewCFunction2(
        ctx, list[i].func, list[i].name, 0,
        list[i].func == exception_with_data ? JS_CFUNC_constructor_or_func : JS_CFUNC_generic, 0);
    JS_HideFromStacks(f);
    JS_SetPropertyStr(ctx, o, list[i].name, f);
  }
  JS_SetPropertyStr(ctx, global, name, o);
}

static const char *embedded; /* a program that every realm has before any other */

static JSContext *new_realm(Runner *r, int group, const char *name) {
  JSContext *ctx = need(JS_NewContext(r->rt));
#ifdef QJS_HAVE_INTL
  qjs_intl_install(ctx);
#endif
  static const char tagged[] = "Object.defineProperty(globalThis, Symbol.toStringTag, {value: 'global', writable: true, configurable: true})";
  JSValue global = JS_GetGlobalObject(ctx);
  JSValue tag = JS_Eval(ctx, tagged, strlen(tagged), "", JS_EVAL_TYPE_GLOBAL);
  if (JS_IsException(tag)) fail("the realm does not start");
  JS_FreeValue(ctx, tag);
  /* as that of a page, the global object has a prototype of its own */
  JSValue proto = JS_NewObject(ctx);
  JS_SetPrototype(ctx, global, proto);
  JS_FreeValue(ctx, proto);
  if (r->nrealms == 64) fail("too many realms");
  r->realms[r->nrealms++] = (Realm){group, ctx};
  if (expose_gc) JS_SetPropertyStr(ctx, global, "gc", JS_NewCFunction(ctx, global_gc, "gc", 0));
  if (natives) {
    static const char *const names[] = {
        "$AbortJS", "$ArrayBufferDetach", "$ClearStepping", "$CompileBaseline", "$DeoptimizeFunction",
        "$DisableOptimizationFinalization", "$EnsureFeedbackVectorForFunction", "$ExhaustInterruptBudget",
        "$FinalizeOptimization", "$GetOptimizationStatus", "$IsBeingInterpreted",
        "$IsConcurrentRecompilationSupported", "$IsLiftoffFunction", "$IsMaglevEnabled",
        "$IsTurboFanFunction", "$IsTurbofanEnabled", "$IsWasmDebugFunction", "$NeverOptimizeFunction",
        "$NotifyContextDisposed", "$OptimizeFunctionOnNextCall", "$OptimizeMaglevOnNextCall", "$OptimizeOsr",
        "$PrepareFunctionForOptimization", "$WaitForBackgroundOptimization", "$WasmEnterDebugging",
        "$WasmLeaveDebugging", "$WasmTierUpFunction",};
    for (size_t i = 0; i < countof(names); i++)
      JS_SetPropertyStr(ctx, global, names[i], JS_NewCFunction(ctx, nothing, names[i], 0));
    JS_SetPropertyStr(ctx, global, "$CollectGarbage", JS_NewCFunction(ctx, global_gc, "", 0));
    JS_SetPropertyStr(ctx, global, "$PerformMicrotaskCheckpoint", JS_NewCFunction(ctx, checkpoint, "", 0));
    JS_SetPropertyStr(ctx, global, "$EnqueueMicrotask", JS_NewCFunction(ctx, enqueue, "", 1));
    JS_SetPropertyStr(ctx, global, "$Call", JS_NewCFunction(ctx, call_with, "", 2));
    JS_SetPropertyStr(ctx, global, "$StringMaxLength", JS_NewCFunction(ctx, string_max, "", 0));
    JS_SetPropertyStr(ctx, global, "$GetGeneratorScopeCount", JS_NewCFunction(ctx, generator_scopes, "", 1));
    JS_SetPropertyStr(ctx, global, "$GetGeneratorScopeDetails", JS_NewCFunction(ctx, generator_scope, "", 2));
    JS_SetPropertyStr(ctx, global, "$SetGeneratorScopeVariableValue", JS_NewCFunction(ctx, set_generator_variable, "", 4));
    JS_SetPropertyStr(ctx, global, "$ScheduleBreak", JS_NewCFunction(ctx, schedule_break, "", 0));
  }
  if (embedded) {
    JSValue v = JS_Eval(ctx, embedded, strlen(embedded), "", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(v)) fail("the embedded script does not run");
    JS_FreeValue(ctx, v);
  }
  if (r->backend) {
    if (JS_IsUndefined(r->id_key)) {
      r->id_key = JS_NewPrivateSymbol(ctx, "id");
      r->hidden_key = JS_NewPrivateSymbol(ctx, "notInspectable");
      r->data_key = JS_NewPrivateSymbol(ctx, "data");
    }
    JS_SetPropertyStr(ctx, global, "setTimeout", JS_NewCFunction(ctx, set_timeout, "setTimeout", 0));
    add_object(ctx, global, "inspector", kInspector, countof(kInspector));
    fire_created(r, ctx, group, name);
    if (!qjs_cdp_add_console(r->agent, ctx)) fail("no console");
  } else {
    add_object(ctx, global, "utils", kUtils, countof(kUtils));
    add_object(ctx, global, "console", kFrontendConsole, countof(kFrontendConsole));
  }
  JS_FreeValue(ctx, global);
  return ctx;
}

static void run_thread(void *opaque) {
  Runner *r = opaque;
  r->rt = need(JS_NewRuntime());
#if QJS_EMBED
  JS_SetCodegenHook(r->rt, may_codegen, r);
#endif
  JS_SetMemoryLimit(r->rt, (size_t)memory_mb << 20);
  if (r->backend && stack_kb > 0) JS_SetMaxStackSize(r->rt, (size_t)stack_kb << 10);
  JS_SetRuntimeOpaque(r->rt, r);
  r->id_key = r->hidden_key = r->data_key = JS_UNDEFINED;
  JS_SetModuleLoaderFunc(r->rt, module_name, no_module, NULL);
  if (r->backend) {
    QJSCDPClient c = {0};
    c.opaque = r;
    c.send = send_to_frontend;
    c.isolate_id = 0;
    c.default_context = client_default_context;
    c.inspectable = client_inspectable;
    c.exception_data = client_exception_data;
    c.run_jobs = true;
    c.message_in_text = true;
    c.now_ms = client_now;
    c.memory_info = client_memory;
    c.console_message = client_console;
    c.command_line_api = client_command_line_api;
    c.run_if_waiting = client_run_if_waiting;
    c.script_url = client_url;
    c.async_depth_changed = client_depth;
    c.on_interrupt = client_interrupt;
    r->agent = need(qjs_cdp_new_agent(r->rt, &c));
    qjs_cdp_set_wait_hook(r->agent, wait_paused, r);
    JS_SetHostPromiseRejectionTracker(r->rt, on_rejection, r);
  }
  js_mutex_lock(&r->lock);
  r->ready = true;
  js_cond_broadcast(&r->cond);
  js_mutex_unlock(&r->lock);
  run_loop(r, false);
}

static void start(Runner *r) {
  js_mutex_init(&r->lock);
  js_cond_init(&r->cond);
  if (js_thread_create(&r->thread, run_thread, r, 0)) fail("no thread");
  js_mutex_lock(&r->lock);
  while (!r->ready) js_cond_wait(&r->cond, &r->lock);
  js_mutex_unlock(&r->lock);
}

static void first_realm(Runner *r, Task *t) { new_realm(r, t->group, ""); }

int main(int argc, char **argv) {
#ifdef QJS_INTL_DESKTOP_PLATFORM
  qjs_intl_install_desktop_platform();
#endif
  js_mutex_init(&done_lock);
  js_cond_init(&done_cond);
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--root") && i + 1 < argc) root = argv[++i];
    else if (!strcmp(argv[i], "--embed") && i + 1 < argc) printf("Embedding script '%s'\n", embedded = argv[++i]);
    else if (!strcmp(argv[i], "--expose-gc") || !strcmp(argv[i], "--expose_gc")) expose_gc = true;
    else if (!strcmp(argv[i], "--allow-natives-syntax")) natives = true;
    else if (!strncmp(argv[i], "--stack-size=", 13)) stack_kb = atoi(argv[i] + 13);
    else if (!strncmp(argv[i], "--memory=", 9)) memory_mb = atoi(argv[i] + 9);
  }
  start(&frontend);
  start(&backend);
  Task *t = new_task(first_realm, true);
  t->group = 1;
  append(&frontend, t);
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--root") || !strcmp(argv[i], "--embed")) {
      i++;
      continue;
    }
    if (argv[i][0] == '-') continue;
    t = new_task(run_text, false);
    t->group = 1;
    t->text = read_file(argv[i]);
    if (!t->text) fail("a script cannot be read");
    append(&frontend, t);
  }
  js_thread_join(frontend.thread);
  return 0;
}
