/* The domains Runtime and Console: contexts, evaluation, messages. Part of
   quickjs-cdp.c. */

/* ---- answers and events ---- */

/* Takes msg. `answer`: it goes to who asked, an event to every frontend of the
   session. */
static void send_message(Session *s, Json *msg, bool answer) {
  QJSCDPAgent *agent = s->agent;
  size_t len = 0;
  char *text = agent->dead || s->dead ? NULL : json_print(msg, &len);
  json_free(msg);
  if (text)
    agent->client.send(
        agent->client.opaque,
        s->shared ? (answer ? s->asker : s->only_asker ? s->asker : NULL)
                  : s->handle,
        text, len);
  free(text);
}

static void send_result(Session *s, int id, Json *result) {
  Json *m = json_object();
  json_set_int(m, "id", id);
  json_set(m, "result", result ? result : json_object());
  send_message(s, m, true);
}

static void send_error_code(
    Session *s, int id, int code, const char *message, const char *data) {
  Json *e = json_object(), *m = json_object();
  json_set_int(e, "code", code);
  json_set_string(e, "message", message);
  if (data) json_set_string(e, "data", data);
  json_set_int(m, "id", id);
  json_set(m, "error", e);
  send_message(s, m, true);
}

static void send_error(Session *s, int id, const char *message) {
  send_error_code(s, id, -32000, message, NULL);
}

static void send_invalid(Session *s, int id, const char *message) {
  send_error_code(s, id, -32602, message, NULL);
}

static void send_event(Session *s, const char *method, Json *params) {
  Json *m = json_object();
  json_set_string(m, "method", method);
  json_set(m, "params", params ? params : json_object());
  send_message(s, m, false);
}

/* Sessions can go while they are walked: `next` is read before each step, and a
   session that ends stays in memory until nothing runs in the agent. */
#define EACH_SESSION(s, agent, of_group)                               \
  for (Session *s = (agent)->sessions, *next_##s; s; s = next_##s)     \
    if ((next_##s = s->next, !s->dead) &&                              \
        (s->shared || s->group == (of_group)))

/* ---- contexts ---- */

static Context *context_of(QJSCDPAgent *agent, const JSContext *ctx) {
  for (int i = 0; i < agent->ncontexts; i++)
    if (agent->contexts[i]->ctx == ctx) return agent->contexts[i];
  return NULL;
}

static Context *context_by_id(Session *s, int id) {
  QJSCDPAgent *agent = s->agent;
  for (int i = 0; i < agent->ncontexts; i++)
    if (agent->contexts[i]->id == id &&
        (s->shared || agent->contexts[i]->group == s->group))
      return agent->contexts[i];
  return NULL;
}

static Context *default_context(Session *s) {
  QJSCDPAgent *agent = s->agent;
  if (agent->client.default_context) {
    JSContext *ctx =
        agent->client.default_context(agent->client.opaque, s->group);
    return ctx ? context_of(agent, ctx) : NULL;
  }
  for (int i = 0; i < agent->ncontexts; i++)
    if (s->shared || agent->contexts[i]->group == s->group)
      return agent->contexts[i];
  return NULL;
}

static Session *session_by_number(
    JSContext *ctx, int number, QJSCDPAgent **pagent) {
  for (QJSCDPAgent *a = agents; a; a = a->next_agent) {
    if (a->rt != JS_GetRuntime(ctx)) continue;
    for (Session *s = a->sessions; s; s = s->next)
      if (s->number == number && !s->dead) {
        *pagent = a;
        return s;
      }
  }
  return NULL;
}

static QJSCDPAgent *agent_of(JSContext *ctx) {
  for (QJSCDPAgent *a = agents; a; a = a->next_agent)
    if (a->rt == JS_GetRuntime(ctx) && !a->dead) return a;
  return NULL;
}

/* The context that a request names in `key` or by "uniqueContextId", or the
   default one. NULL: the request is answered. */
static Context *wanted_context(
    Session *s, int id, const Json *params, const char *key) {
  const char *unique = json_get_string(params, "uniqueContextId");
  Context *c;
  if (json_get(params, key)) {
    if (unique) {
      send_invalid(
          s, id, "contextId and uniqueContextId are mutually exclusive");
      return NULL;
    }
    c = context_by_id(s, json_get_int(params, key, 0));
    if (!c) send_error(s, id, "Cannot find context with specified id");
    return c;
  }
  if (unique) {
    long long hi, lo;
    if (sscanf(unique, "%lld.%lld", &hi, &lo) != 2) {
      send_invalid(s, id, "invalid uniqueContextId");
      return NULL;
    }
    for (int i = 0; i < s->agent->ncontexts; i++)
      if (strcmp(s->agent->contexts[i]->unique, unique) == 0)
        return s->agent->contexts[i];
    send_invalid(s, id, "uniqueContextId not found");
    return NULL;
  }
  c = default_context(s);
  if (!c) send_error(s, id, "Cannot find default execution context");
  return c;
}

static bool reported(const Session *s, int context) {
  for (int i = 0; i < s->nreported; i++)
    if (s->reported[i] == context) return true;
  return false;
}

static void report_context(Session *s, const Context *c) {
  if (!s->runtime_enabled || s->shared) return;
  Json *d = json_object(), *p = json_object();
  json_set_int(d, "id", c->id);
  json_set_string(d, "origin", c->origin);
  json_set_string(d, "name", c->name);
  json_set_string(d, "uniqueId", c->unique);
  if (c->aux && *c->aux) json_set(d, "auxData", json_parse(c->aux, strlen(c->aux)));
  json_set(p, "context", d);
  if (grow(&s->reported, s->nreported, sizeof(int)))
    s->reported[s->nreported++] = c->id;
  send_event(s, "Runtime.executionContextCreated", p);
}

/* ---- the objects the frontend holds ---- */

/* The first part of the ids of a session's objects. Only a trusted one is told the number of the isolate. */
static long long id_prefix(const Session *s) {
  return s->trusted ? s->agent->isolate_id : -(long long)s->number;
}

/* Freeing a value can run the program's finalizers, so the table is in order
   before. */
static void forget_object(Session *s, int i) {
  Object o = s->objs[i];
  memmove(
      s->objs + i, s->objs + i + 1, sizeof(Object) * (size_t)(--s->nobjs - i));
  free(o.group);
  JS_FreeValue(o.ctx, o.value);
  JS_FreeContext(o.ctx);
}

/* Keeps `v`, or nothing if that is JS_UNDEFINED, as the $_ of the session. */
static void set_shown(Session *s, Context *c, JSValueConst v) {
  int i = 0;
  while (i < c->nlast && c->last[i].session != s->number) i++;
  if (i == c->nlast) {
    if (JS_IsUndefined(v) || !grow(&c->last, c->nlast, sizeof(*c->last))) return;
    c->last[c->nlast++] = (struct Shown){s->number, JS_UNDEFINED};
  }
  JSValue old = c->last[i].value;
  c->last[i].value = JS_DupValue(c->ctx, v);
  if (JS_IsUndefined(v)) c->last[i] = c->last[--c->nlast];
  JS_FreeValue(c->ctx, old);
}

static JSValue shown_last(const Session *s, const Context *c) {
  for (int i = 0; i < c->nlast; i++)
    if (c->last[i].session == s->number) return JS_DupValue(c->ctx, c->last[i].value);
  return JS_UNDEFINED;
}

static void forget_shown(Session *s) {
  for (int i = 0; i < s->agent->ncontexts; i++) set_shown(s, s->agent->contexts[i], JS_UNDEFINED);
}

static void release_promise(Waiting *w);

static void release_group(Session *s, const char *group) {
  if (strcmp(group, "console") == 0) forget_shown(s);
  if (!*group) return;
  for (Waiting *w = s->agent->waiting; w; w = w->next)
    if (w->session == s && w->group && strcmp(w->group, group) == 0) release_promise(w);
  for (int i = s->nobjs - 1; i >= 0; i--)
    if (i < s->nobjs && s->objs[i].group &&
        strcmp(s->objs[i].group, group) == 0)
      forget_object(s, i);
}

static void release_context_objects(Session *s, int context) {
  for (int i = s->nobjs - 1; i >= 0; i--)
    if (i < s->nobjs && s->objs[i].context == context) forget_object(s, i);
}

/* NULL: the request is answered, unless `id` is negative. */
static Object *find_object(Session *s, int id, const char *object_id) {
  long long isolate;
  int context, number;
  char rest;
  const char *error;

  if (s->shared) {
    number = object_id ? atoi(object_id) : 0;
    for (int i = 0; i < s->nobjs; i++)
      if (s->objs[i].id == number) return &s->objs[i];
    if (id >= 0) send_error(s, id, "no such object");
    return NULL;
  }
  if (!object_id ||
      sscanf(object_id, "%lld.%d.%d%c", &isolate, &context, &number, &rest) !=
          3) {
    error = "Invalid remote object id";
  } else if (
      isolate != id_prefix(s) || !context_by_id(s, context)) {
    error = "Cannot find context with specified id";
  } else {
    for (int i = 0; i < s->nobjs; i++)
      if (s->objs[i].id == number && s->objs[i].context == context)
        return &s->objs[i];
    error = "Could not find object with given id";
  }
  if (id >= 0) send_error(s, id, error);
  return NULL;
}

/* ---- stacks ---- */

/* What the protocol says about a frame, for a pause as well as for a trace. */
typedef struct {
  JSContext *ctx;
  Json *func, *url;
  const Script *script;
  int script_id, line, col; /* from 1 */
} FrameInfo;

static const char *script_url(QJSCDPAgent *agent, const Script *script) {
  (void)agent;
  /* the whole source of a data: URL is of no use to anybody */
  return script && strncmp(script->url, "data:", 5) != 0 ? script->url : "";
}

/* What the agent compiles for itself is hidden from the sessions, and has numbers far from those of the program's scripts. */
static void hide_scripts(QJSCDPAgent *agent) {
  if (agent->hidden_scripts++) return;
  if (agent->next_hidden_id < JS_DEBUG_OWN_SCRIPTS || agent->next_hidden_id > 0xf0000000u)
    agent->next_hidden_id = JS_DEBUG_OWN_SCRIPTS;
  agent->shown_id = JS_SetNextScriptId(agent->rt, agent->next_hidden_id);
}

static void show_scripts(QJSCDPAgent *agent) {
  if (--agent->hidden_scripts) return;
  agent->next_hidden_id = JS_SetNextScriptId(agent->rt, agent->shown_id);
}

/* 0: a frame that is not shown. -1: there are no more. */
static int read_frame(
    QJSCDPAgent *agent, JSContext *ctx, int level, FrameInfo *f) {
  JSDebugFrameInfo info;

  memset(f, 0, sizeof(*f));
  if (JS_GetFrameInfoAtLevel(ctx, level, &info) < 0) return -1;
  if (info.is_native || !info.realm) return 0;
  f->ctx = info.realm;
  f->script_id = (int)info.script_id;
  f->script = script_by_id(agent, info.script_id);
  if (f->script && f->script->internal) return 0;
  JSValue name = JS_GetDebugFrameName(ctx, level);
  const char *func = JS_IsString(name) ? JS_ToCString(ctx, name) : NULL;
  JS_FreeValue(ctx, name);
  f->func = json_string(
      func && strcmp(func, "<eval>") != 0 && strcmp(func, "<anonymous>") != 0
          ? func
          : "");
  if (func) JS_FreeCString(ctx, func);
  if (f->script) {
    f->url = json_string(script_url(agent, f->script));
  } else {
    const char *file = info.filename != JS_ATOM_NULL
                           ? JS_AtomToCString(ctx, info.filename)
                           : NULL;
    f->url = json_string(file);
    if (file) JS_FreeCString(ctx, file);
  }
  f->line = info.line > 0 ? info.line : 1;
  f->col = info.col > 0 ? info.col : 1;
  JS_GetDebugStackPlace(agent->rt, info.script_id, &f->line, &f->col);
  return 1;
}

static void release_frame(FrameInfo *f) {
  json_free(f->func);
  json_free(f->url);
}

static Json *location(int script_id, int line, int col) {
  Json *l = json_object();
  json_set_id(l, "scriptId", script_id);
  json_set_int(l, "lineNumber", line - 1);
  json_set_int(l, "columnNumber", col - 1);
  return l;
}

static int trace_limit(const QJSCDPAgent *agent) {
  int n = -1;
  for (const Session *s = agent->sessions; s; s = s->next)
    if (!s->dead && s->stack_size > n) n = s->stack_size;
  return n < 0 ? 200 : n;
}

/* The frames of the stack as it is, for a trace. */
static Json *capture_frames(
    QJSCDPAgent *agent, JSContext *ctx, int skip, int max) {
  Json *frames = json_array();
  FrameInfo f;
  int r;

  JS_HoldDebugStack(ctx, true);
  for (int level = 0, n = 0;
       n < max && (r = read_frame(agent, ctx, level, &f)) >= 0; level++) {
    if (r == 0) continue;
    if (skip > 0) {
      skip--;
    } else {
      Json *frame = json_object();
      json_set(frame, "functionName", f.func);
      json_set_id(frame, "scriptId", f.script_id);
      json_set(frame, "url", f.url);
      json_set_int(frame, "lineNumber", f.line - 1);
      json_set_int(frame, "columnNumber", f.col - 1);
      f.func = f.url = NULL;
      json_push(frames, frame);
      n++;
    }
    release_frame(&f);
  }
  JS_HoldDebugStack(ctx, false);
  return frames;
}

static AsyncStack *async_stack(QJSCDPAgent *agent, uint32_t id) {
  if (id == 0 || !agent->stacks) return NULL;
  AsyncStack *s = &agent->stacks[id % MAX_ASYNC_STACKS];
  return s->id == id ? s : NULL;
}

static uint32_t running_stack(const QJSCDPAgent *agent) {
  return agent->nrunning ? agent->running[agent->nrunning - 1] : 0;
}

/* The stack of another program that led to what runs, or NULL. */
static const ExternalStack *outer_stack(const QJSCDPAgent *agent) {
  const ExternalStack *e = agent->nexternal ? &agent->external[agent->nexternal - 1] : NULL;
  return e && e->running == agent->nrunning ? e : NULL;
}

/* A Runtime.StackTraceId: what the frontend can ask for. `debugger` is NULL for a stack of this program. */
static Json *stack_id(uint32_t id, const char *debugger) {
  Json *t = json_object();
  char name[16];
  snprintf(name, sizeof(name), "%u", (unsigned)id);
  json_set_string(t, "id", name);
  if (debugger) json_set_string(t, "debuggerId", debugger);
  return t;
}

/* The stack `id` and what led to it, `depth` of them. */
static Json *stored_trace(QJSCDPAgent *agent, uint32_t id, int depth) {
  Json *first = NULL, *last = NULL;
  const AsyncStack *s = async_stack(agent, id);

  for (int n = 0; s && n < depth; n++) {
    Json *trace = json_object();
    if (!trace) break;
    if (s->what && *s->what) json_set_string(trace, "description", s->what);
    json_set(trace, "callFrames", json_copy(s->frames));
    if (last)
      json_set(last, "parent", trace);
    else
      first = trace;
    last = trace;
    if (s->outer_debugger) json_set(trace, "parentId", stack_id(s->outer, s->outer_debugger));
    /* an older one may have made room, and its place may be taken */
    s = s->parent && s->parent != s->id ? async_stack(agent, s->parent) : NULL;
  }
  if (s && last) json_set(last, "parentId", stack_id(s->id, NULL)); /* the frontend can ask for the rest */
  return first;
}

/* A Runtime.StackTrace of what runs. NULL: nothing does. Without `async` it only names what led to it. */
static Json *stack_trace(
    QJSCDPAgent *agent, JSContext *ctx, int skip, int max, bool async) {
  Json *frames = capture_frames(agent, ctx, skip, max);
  Json *parent = async && agent->async_depth
                     ? stored_trace(
                           agent, running_stack(agent), agent->async_depth)
                     : NULL;
  if ((!frames || !frames->first) && !parent) {
    json_free(frames);
    return NULL;
  }
  Json *t = json_object();
  json_set(t, "callFrames", frames);
  json_set(t, "parent", parent);
  if (agent->async_depth && !parent) {
    const ExternalStack *outer = outer_stack(agent);
    const AsyncStack *before = async_stack(agent, running_stack(agent));
    if (outer) json_set(t, "parentId", stack_id(outer->id, outer->debugger));
    else if (before) json_set(t, "parentId", stack_id(before->id, NULL));
  }
  return t;
}

/* ---- exceptions ---- */

static void forget_throw(QJSCDPAgent *agent) {
  Throw *t = &agent->thrown;
  JSValue v = t->value;
  json_free(t->trace);
  t->trace = NULL;
  t->script_id = t->line = t->col = 0;
  t->value = JS_UNINITIALIZED;
  JS_FreeValueRT(agent->rt, v);
}

/* Does somebody listen to the console of the context? */
static bool has_runtime(QJSCDPAgent *agent, JSContext *ctx) {
  const Context *c = context_of(agent, ctx);
  if (!c) return false;
  EACH_SESSION(s, agent, c->group)
    if (s->runtime_enabled) return true;
  return false;
}

/* An Error was made, or a source had a mistake at `line`. */
static void on_error(
    JSContext *ctx, JSValueConst error, int line, int col, void *opaque) {
  QJSCDPAgent *agent = opaque;
  if (agent->dead) return;
  const bool wanted = has_runtime(agent, ctx);
  if (!wanted && !line) return;
  Made *m = &agent->made[agent->next_made++ % MAX_MADE];
  json_free(m->trace);
  m->error = JS_VALUE_GET_PTR(error);
  m->line = line;
  m->col = col;
  m->trace = !wanted ? NULL
                     : stack_trace(agent, ctx, 0, trace_limit(agent), true);
}

static const Made *made_at(const QJSCDPAgent *agent, JSValueConst error) {
  if (!JS_IsError(error)) return NULL;
  for (unsigned i = 1; i <= MAX_MADE; i++) {
    const Made *m = &agent->made[(agent->next_made - i) % MAX_MADE];
    if (m->error == JS_VALUE_GET_PTR(error)) return m;
  }
  return NULL;
}

/* Called at each throw: the place is gone once the exception is caught. */
static void remember_throw(
    QJSCDPAgent *agent, JSContext *ctx, JSValueConst exception,
    bool uncaught) {
  FrameInfo f;
  int r;
  forget_throw(agent);
  agent->thrown.value = JS_DupValue(ctx, exception);
  /* an Error has the stack it was made on */
  if (uncaught && !JS_IsError(exception) && has_runtime(agent, ctx))
    agent->thrown.trace = stack_trace(agent, ctx, 0, trace_limit(agent), true);
  for (int level = 0; (r = read_frame(agent, ctx, level, &f)) >= 0; level++) {
    if (r == 0) continue;
    agent->thrown.script_id = f.script_id;
    agent->thrown.line = f.line;
    agent->thrown.col = f.col;
    release_frame(&f);
    break;
  }
}

/* The first place in the text of an error's stack. */
static bool place_in_stack(
    QJSCDPAgent *agent, JSContext *ctx, JSValueConst exception, int *script,
    int *line, int *col, Json **url) {
  JSValue v = JS_IsError(exception) ? builtin_property(ctx, exception, "stack")
                                    : JS_UNDEFINED;
  Json *text = JS_IsString(v) ? text_of(ctx, v) : NULL;
  bool ok = false;
  JS_FreeValue(ctx, v);
  if (text) {
    const char *at = strstr(text->text, "at ");
    const char *end = at ? strchr(at, '\n') : NULL;
    if (at) {
      if (!end) end = at + strlen(at);
      if (end > at && end[-1] == ')') end--;
      const char *p = end;
      int colons = 0;
      while (p > at && colons < 2)
        if (*--p == ':') colons++;
      if (colons == 2 && sscanf(p, ":%d:%d", line, col) == 2) {
        const char *from = p;
        while (from > at && from[-1] != '(' && from[-1] != ' ') from--;
        *url = json_text(J_STRING, from, (size_t)(p - from));
        ok = true;
      }
    }
    json_free(text);
  }
  if (ok) {
    *script = 0;
    for (int i = agent->nscripts - 1; i >= 0 && *url; i--)
      if (strcmp(agent->scripts[i]->name, (*url)->text) == 0) {
        *script = (int)agent->scripts[i]->id;
        if (*script < FIRST_TOLD_SCRIPT) break; /* else the engine may know it too */
      }
  }
  return ok;
}

/* Where an exception was thrown, or else where the Error was made, and the
   stack that goes with it. With `look` the text of its stack may tell. */
static bool exception_place(
    QJSCDPAgent *agent, JSContext *ctx, JSValueConst exc, bool look,
    int *script, int *line, int *col, Json **trace) {
  const Throw *t = &agent->thrown;
  const Made *m = made_at(agent, exc);
  Json *url = NULL;
  const bool here = !JS_IsUninitialized(t->value) &&
                    JS_IsSameValue(ctx, t->value, exc) && t->line;

  *script = 0;
  *line = *col = 1;
  *trace = json_copy(m ? m->trace : here ? t->trace : NULL);
  if (m && m->line) {
    *line = m->line;
    *col = m->col;
    *script = (int)agent->failed_script;
    return true;
  }
  if (here) {
    *script = t->script_id;
    *line = t->line;
    *col = t->col;
    return true;
  }
  const Json *top = json_get(*trace, "callFrames");
  if (top) top = top->first;
  if (top) {
    *script = json_get_int(top, "scriptId", 0);
    *line = json_get_int(top, "lineNumber", 0) + 1;
    *col = json_get_int(top, "columnNumber", 0) + 1;
    return true;
  }
  if (look && place_in_stack(agent, ctx, exc, script, line, col, &url)) {
    json_free(url);
    if (*script == 0) *script = (int)agent->failed_script;
    return true;
  }
  *script = (int)agent->failed_script;
  return *script != 0;
}

/* An ExceptionDetails for an exception that was caught. */
static Json *exception_details(
    Session *s, JSContext *ctx, JSValueConst exc, const char *group,
    const char *text, bool rejected, bool with_exception) {
  QJSCDPAgent *agent = s->agent;
  Json *d = json_object();
  int script = 0, line = 1, col = 1;
  Json *trace = NULL;

  exception_place(agent, ctx, exc, !rejected, &script, &line, &col, &trace);
  if (rejected) {
    /* only an Error says where it comes from, and V8 counts that place from 1 */
    const Json *top = JS_IsError(exc) ? json_get(trace, "callFrames") : NULL;
    if (top) top = top->first;
    const char *id = top ? json_get_string(top, "scriptId") : NULL;
    script = id ? atoi(id) : 0;
    line = top ? json_get_int(top, "lineNumber", 0) + 2 : 1;
    col = top ? json_get_int(top, "columnNumber", 0) + 2 : 1;
    if (!top) {
      json_free(trace);
      trace = NULL;
    }
  }
  /* the debugger made this one, at no place of the program */
  const bool own = agent->effect_error && JS_IsError(exc) && JS_VALUE_GET_PTR(exc) == agent->effect_error;
  if (own) {
    line = col = 0;
    json_free(trace);
    trace = NULL;
  }
  json_set_int(d, "exceptionId", ++agent->exception_id);
  json_set_string(d, "text", text);
  json_set_int(d, "lineNumber", line - 1);
  json_set_int(d, "columnNumber", col - 1);
  /* what an awaited promise was rejected with may come from no script */
  if (script || own || !rejected) json_set_id(d, "scriptId", script);
  json_set(d, "stackTrace", trace);
  if (with_exception)
    json_set(
        d, "exception",
        wrap(s, ctx, exc, group, JS_IsError(exc) ? WRAP_ID : WRAP_PREVIEW));
  if (agent->client.exception_data) {
    char *data =
        agent->client.exception_data(agent->client.opaque, ctx, exc);
    if (data) json_set(d, "exceptionMetaData", json_parse(data, strlen(data)));
    free(data);
  }
  return d;
}

/* ---- running code for the frontend ---- */

/* Jobs run where nothing else does, if the embedder leaves that to the
   agent. */
static void run_jobs(QJSCDPAgent *agent) {
  JSContext *ctx;
  if (!agent->client.run_jobs || agent->running_jobs || agent->paused ||
      agent->ncontexts == 0 || JS_GetStackDepth(agent->contexts[0]->ctx) > 0)
    return;
  agent->running_jobs = true;
  while (JS_ExecutePendingJob(agent->rt, &ctx) != 0)
    if (JS_HasException(ctx)) drop_exception(ctx);
  agent->running_jobs = false;
}

/* The error for a change that was tried where nothing may change. */
static void throw_effect(QJSCDPAgent *agent, JSContext *ctx) {
  JS_ThrowSideEffect(ctx);
  JSValue e = JS_GetException(ctx);
  agent->effect_error = JS_IsObject(e) ? JS_VALUE_GET_PTR(e) : NULL;
  JS_Throw(ctx, e);
}

static bool was_terminated(QJSCDPAgent *agent, JSContext *ctx) {
  if (agent->cut_short) {
    agent->cut_short = false;
    if (JS_HasException(ctx)) drop_exception(ctx);
    return true;
  }
  if (!agent->terminating && !agent->timed_out) return false;
  if (JS_HasException(ctx)) drop_exception(ctx);
  if (agent->ncontexts == 0 ||
      JS_GetStackDepth(agent->contexts[0]->ctx) == 0 || agent->timed_out)
    forget_end(agent);
  agent->timed_out = false;
  return true;
}

static void begin_quiet(QJSCDPAgent *agent);
static bool stop_quiet(QJSCDPAgent *agent, JSContext *ctx);

/* What Runtime.evaluate and its like answer, `v` or the pending exception. Where the evaluation could change nothing
   (agent->answer_quietly) its description cannot either. Takes v. */
static void send_evaluation(
    Session *s, int id, JSContext *ctx, JSValue v, const char *group,
    const WrapOptions *opt) {
  QJSCDPAgent *agent = s->agent;
  bool quiet = agent->answer_quietly;
  Json *r, *o = NULL;
  const char *error = NULL;

  agent->answer_quietly = false;
  if (!JS_IsException(v)) {
    if (quiet) begin_quiet(agent);
    o = wrap_with(s, ctx, v, group, opt, &error);
    if (quiet && stop_quiet(agent, ctx)) {
      json_free(o);
      o = NULL;
      JS_FreeValue(ctx, v);
      throw_effect(agent, ctx);
      v = JS_EXCEPTION;
      quiet = false;
    }
  }
  if (JS_IsException(v)) {
    if (was_terminated(agent, ctx)) {
      send_error(s, id, ENDED);
      return;
    }
    JSValue exc = JS_GetException(ctx);
    for (;;) {
      if (quiet) begin_quiet(agent);
      r = json_object();
      json_set(
          r, "result",
          wrap(s, ctx, exc, group, JS_IsError(exc) ? WRAP_ID : WRAP_PREVIEW));
      json_set(
          r, "exceptionDetails",
          exception_details(s, ctx, exc, group, "Uncaught", false, true));
      if (!quiet || !stop_quiet(agent, ctx)) break;
      json_free(r);
      JS_FreeValue(ctx, exc);
      throw_effect(agent, ctx);
      exc = JS_GetException(ctx);
      quiet = false;
    }
    JS_FreeValue(ctx, exc);
    agent->effect_error = NULL;
    if (was_terminated(agent, ctx)) {
      json_free(r);
      send_error(s, id, ENDED);
    } else {
      send_result(s, id, r);
    }
    return;
  }
  /* the program can have been asked for the description, and have been stopped there */
  if (was_terminated(agent, ctx)) {
    json_free(o);
    send_error(s, id, ENDED);
  } else if (error) {
    if (strcmp(error, "Internal error") == 0)
      send_error_code(s, id, -32603, error, NULL);
    else
      send_error(s, id, error);
  } else {
    Context *c = context_of(agent, ctx);
    if (c && group && strcmp(group, "console") == 0) set_shown(s, c, v);
    r = json_object();
    json_set(r, "result", o);
    send_result(s, id, r);
  }
  JS_FreeValue(ctx, v);
}

/* False: the request is answered. */
static bool read_wrap_options(
    Session *s, int id, const Json *params, WrapOptions *opt) {
  const Json *ser = json_get(params, "serializationOptions");
  memset(opt, 0, sizeof(*opt));
  if (ser) {
    const char *mode = json_get_string(ser, "serialization");
    if (!mode) mode = "";
    if (strcmp(mode, "deep") == 0) {
      const Json *extra = json_get(ser, "additionalParameters");
      opt->mode = WRAP_DEEP;
      opt->max_depth = json_get_int(ser, "maxDepth", INT32_MAX);
      opt->parameters = extra;
      for (const Json *e = extra ? extra->first : NULL; e; e = e->next)
        if (e->kind != J_STRING &&
            (e->kind != J_RAW || strchr(e->text, '.'))) {
          send_invalid(
              s, id,
              "Values of serializationOptions.additionalParameters can be "
              "only of type string or integer.");
          return false;
        }
    } else if (strcmp(mode, "json") == 0) {
      opt->mode = WRAP_JSON;
    } else if (strcmp(mode, "idOnly") == 0) {
      opt->mode = WRAP_ID;
    } else {
      char *text = text_format(
          "Unknown serializationOptions.serialization value %s", mode);
      send_invalid(s, id, text ? text : "Unknown value");
      free(text);
      return false;
    }
  } else if (json_is_true(params, "returnByValue")) {
    opt->mode = WRAP_JSON;
  } else if (json_is_true(params, "generatePreview")) {
    opt->mode = WRAP_PREVIEW;
  }
  return true;
}

/* A script the agent runs for itself: nobody is told of it. */
static JSValue run_internal(
    QJSCDPAgent *agent, JSContext *ctx, const char *text, size_t len) {
  hide_scripts(agent);
  JSValue v = JS_Eval(ctx, text, len, "", JS_EVAL_TYPE_GLOBAL);
  show_scripts(agent);
  return v;
}

/* Runtime.CallArgument. An exception: the request is answered. */
static bool call_argument(
    Session *s, int id, JSContext *ctx, const Json *arg, JSValue *out) {
  const char *object_id = json_get_string(arg, "objectId");
  *out = JS_UNDEFINED;
  if (object_id) {
    const Object *o = find_object(s, -1, object_id);
    const Context *c = context_of(s->agent, ctx);
    if (o && c && o->context == c->id) {
      *out = JS_DupValue(ctx, o->value);
      return true;
    }
    long long isolate;
    int context;
    if (!s->shared && c &&
        sscanf(object_id, "%lld.%d.", &isolate, &context) == 2 &&
        context == c->id && isolate == id_prefix(s))
      send_error(s, id, "Could not find object with given id");
    else if (!s->shared && sscanf(object_id, "%lld.%d.", &isolate, &context) != 2)
      send_error(s, id, "Invalid remote object id");
    else
      send_error(
          s, id,
          "Argument should belong to the same JavaScript world as target "
          "object");
    return false;
  }
  const Json *value = json_get(arg, "value");
  const char *special = json_get_string(arg, "unserializableValue");
  if (!value && !special) return true;
  char *text;
  if (value) {
    size_t len;
    char *json = json_print(value, &len);
    text = text_format("(%s)", json ? json : "");
    free(json);
  } else if (
      strcmp(special, "NaN") == 0 || strcmp(special, "Infinity") == 0 ||
      strcmp(special, "-Infinity") == 0) {
    text = text_format("Number(\"%s\")", special);
  } else {
    text = copy_string(special);
  }
  *out = text ? run_internal(s->agent, ctx, text, strlen(text)) : JS_EXCEPTION;
  free(text);
  if (JS_IsException(*out)) {
    drop_exception(ctx);
    send_error(s, id, "Couldn't parse value object in call argument");
    return false;
  }
  return true;
}

/* ---- requests that wait for a promise ---- */

/* From now on only the program keeps the promise. */
static void release_promise(Waiting *w) {
  JSValue promise = w->promise;
  w->promise = JS_UNDEFINED;
  JS_FreeValueRT(w->agent->rt, promise);
}

static void waiting_unlink(Waiting *w) {
  if (!w->agent) return;
  for (Waiting **p = &w->agent->waiting; *p; p = &(*p)->next)
    if (*p == w) {
      *p = w->next;
      break;
    }
  JSRuntime *rt = w->agent->rt;
  JSValue promise = w->promise;
  w->promise = JS_UNDEFINED;
  w->agent = NULL;
  JS_FreeValueRT(rt, promise); /* it can take `w` along */
}

/* The promise's functions are gone, and with them the last who can settle it.
   Runs inside of the collector: the answer goes out later. */
static void waiting_free(JSRuntime *rt, void *opaque, void *ptr) {
  Waiting *w = opaque;
  (void)rt, (void)ptr;
  if (w->agent) {
    w->lost = true;
    return;
  }
  free(w->group);
  free(w);
}

static void waiting_done(Waiting *w) {
  const bool lost = w->lost;
  waiting_unlink(w);
  if (lost) waiting_free(NULL, w, NULL);
}

static void answer_lost(QJSCDPAgent *agent, const JSContext *ctx, bool all) {
  if (all && agent->dispatching) {
    /* a message is at work: its own answer goes first */
    for (Waiting *w = agent->waiting; w; w = w->next)
      if (!ctx || w->ctx == ctx) {
        w->gone = true;
        w->ctx = NULL;
      }
    return;
  }
  for (Waiting *w = agent->waiting, *next; w; w = next) {
    next = w->next;
    if (!w->lost && !w->gone && !(all && (!ctx || w->ctx == ctx))) continue;
    Session *s = w->session;
    const int id = w->id;
    const bool collected = w->lost && !w->gone && !all;
    void *asker = w->asker;
    waiting_done(w);
    if (s->dead) continue;
    void *outer = s->asker;
    s->asker = asker;
    send_error(
        s, id,
        collected ? "Promise was collected" : "Execution context was destroyed.");
    s->asker = outer;
  }
}

static JSValue on_settled(
    JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv,
    int rejected, JSValueConst *data) {
  size_t size;
  uint8_t *held = JS_GetArrayBuffer(ctx, &size, data[0]);
  Waiting *w = held ? *(Waiting **)held : NULL;
  (void)this_val;
  if (!w || !w->agent || w->gone) return JS_UNDEFINED;
  QJSCDPAgent *agent = w->agent;
  Session *s = w->session;
  JSValueConst v = argc > 0 ? argv[0] : JS_UNDEFINED;
  const int id = w->id;
  const bool repl = w->repl, silent = w->silent;
  const WrapOptions opt = {w->mode, w->max_depth, NULL};
  char *group = copy_string(w->group ? w->group : "");
  void *asker = w->asker, *outer = s->asker;

  waiting_done(w);
  if (s->dead) {
    free(group);
    return JS_UNDEFINED;
  }
  enter(agent);
  s->asker = asker;
  if (!rejected) {
    JSValue r = repl ? JS_GetPropertyStr(ctx, v, "value") : JS_DupValue(ctx, v);
    send_evaluation(s, id, ctx, r, group, &opt);
  } else {
    Json *r = json_object(), *message = NULL;
    const char *error;
    Json *o = wrap_with(s, ctx, v, group, &opt, &error);
    if (JS_IsError(v)) {
      /* "Name: message", without the stack */
      Json *full = error_text(agent, ctx, v);
      char *stop = full ? strstr(full->text, "\n    at ") : NULL;
      if (stop) *stop = 0;
      char *t = text_format(" %s", json_text_of(full));
      message = json_string(t);
      free(t);
      json_free(full);
    }
    char *text = repl ? copy_string("Uncaught")
                      : text_format(
                            "Uncaught (in promise)%s", json_text_of(message));
    json_free(message);
    if (error) {
      json_free(r);
      send_error(s, id, error);
    } else {
      /* a console keeps the place where it was thrown, if a debugger was there to see it */
      const Context *c = context_of(agent, ctx);
      bool seen = false;
      if (repl && !silent && c) EACH_SESSION(d, agent, c->group) seen |= d->debugger_enabled;
      json_set(r, "result", o);
      json_set(
          r, "exceptionDetails",
          exception_details(s, ctx, v, group, text ? text : "", !seen, true));
      send_result(s, id, r);
    }
    free(text);
  }
  s->asker = outer;
  free(group);
  leave(agent);
  return JS_UNDEFINED;
}

/* The answer waits until `v` has settled. Takes v. */
static void wait_for(
    Session *s, int id, JSContext *ctx, JSValue v, const char *group,
    const WrapOptions *opt, bool repl) {
  QJSCDPAgent *agent = s->agent;
  Waiting *w = calloc(1, sizeof(*w)), **place;
  JSValue data = JS_EXCEPTION, promise = JS_EXCEPTION, then = JS_EXCEPTION;
  JSValue fn[2] = {JS_UNDEFINED, JS_UNDEFINED};
  bool ok = false;

  place = malloc(sizeof(*place));
  if (w && place) {
    w->agent = agent;
    w->session = s;
    w->ctx = ctx;
    w->asker = s->asker;
    w->id = id;
    w->mode = opt->mode;
    w->max_depth = opt->max_depth;
    w->repl = repl;
    w->promise = JS_UNDEFINED;
    w->group = copy_string(group ? group : "");
    w->next = agent->waiting;
    *place = w;
    data = JS_NewArrayBuffer(
        ctx, (uint8_t *)place, sizeof(*place), sizeof(*place), waiting_place_free,
        w, false);
  }
  if (!JS_IsException(data)) {
    agent->waiting = w;
    fn[0] = JS_NewCFunctionData(ctx, on_settled, 1, 0, 1, vc(&data));
    fn[1] = JS_NewCFunctionData(ctx, on_settled, 1, 1, 1, vc(&data));
    if (JS_IsPromise(v)) {
      promise = JS_DupValue(ctx, v);
    } else {
      JSValue resolve[2];
      promise = JS_NewPromiseCapability(ctx, resolve);
      if (!JS_IsException(promise)) {
        JSValue r = JS_Call(ctx, resolve[0], JS_UNDEFINED, 1, vc(&v));
        if (JS_IsException(r)) drop_exception(ctx);
        JS_FreeValue(ctx, r);
        JS_FreeValue(ctx, resolve[0]);
        JS_FreeValue(ctx, resolve[1]);
      }
    }
    if (!JS_IsException(promise)) {
      then = JS_PromiseThen(ctx, promise, fn[0], fn[1]);
      ok = !JS_IsException(then);
    }
    if (ok) w->promise = JS_DupValue(ctx, promise);
    else waiting_unlink(w);
  } else {
    free(place);
    free(w);
  }
  if (!ok) {
    drop_exception(ctx);
    send_error_code(s, id, -32603, "Internal error", NULL);
  }
  JS_FreeValue(ctx, then);
  JS_FreeValue(ctx, promise);
  JS_FreeValue(ctx, fn[0]);
  JS_FreeValue(ctx, fn[1]);
  JS_FreeValue(ctx, data);
  JS_FreeValue(ctx, v);
}

/* ---- console ---- */

static double now_ms(QJSCDPAgent *agent) {
  if (agent->client.now_ms) return agent->client.now_ms(agent->client.opaque);
#ifdef _WIN32
  return (double)js__gettimeofday_us() / 1000;
#else
  struct timeval tv;
  gettimeofday(&tv, NULL);
  return (double)tv.tv_sec * 1000 + (double)tv.tv_usec / 1000;
#endif
}

static void free_message(QJSCDPAgent *agent, Message *m) {
  for (int i = 0; i < m->nargs; i++) JS_FreeValueRT(agent->rt, m->args[i]);
  if (m->ctx) JS_FreeContext(m->ctx);
  free(m->args);
  json_free(m->trace);
  json_free(m->text);
  json_free(m->url);
  json_free(m->details);
  json_free(m->console);
  free(m);
}

static bool keeps_async(const char *type) {
  return strcmp(type, "error") == 0 || strcmp(type, "warning") == 0 ||
         strcmp(type, "trace") == 0 || strcmp(type, "assert") == 0;
}

static void report_message(Session *s, Message *m, bool preview) {
  QJSCDPAgent *agent = s->agent;
  Json *p = json_object();

  m->refs++;
  if (m->kind == MESSAGE_CONSOLE) {
    Json *args = json_array();
    Context *c = context_of(agent, m->ctx);
    bool whole = true; /* else its text stands for the arguments */
    json_set_string(p, "type", m->type);
    if (c && m->nargs) {
      JSContext *ctx = m->ctx;
      if (strcmp(m->type, "table") == 0 && preview &&
          JS_IsObject(m->args[0])) {
        JSValue columns = JS_UNDEFINED;
        if (m->nargs > 1 && JS_IsArray(m->args[1])) {
          columns = JS_DupValue(ctx, m->args[1]);
        } else if (m->nargs > 1 && JS_IsString(m->args[1])) {
          columns = JS_NewArray(ctx);
          JS_SetPropertyInt64(ctx, columns, 0, JS_DupValue(ctx, m->args[1]));
        }
        Json *table = wrap_table(s, ctx, m->args[0], columns);
        if (table) json_push(args, table);
        else whole = false;
        JS_FreeValue(ctx, columns);
      } else {
        for (int i = 0; i < m->nargs && whole; i++) {
          Json *arg = wrap(
              s, ctx, m->args[i], "console", preview ? WRAP_PREVIEW : WRAP_ID);
          if (arg) json_push(args, arg);
          else whole = false;
        }
      }
      if (!whole || !context_of(agent, m->ctx)) {
        whole = false;
        json_free(args);
        args = json_array();
      }
    } else {
      whole = false;
    }
    if (!whole && m->text && m->text->len) {
      Json *o = json_object();
      json_set_string(o, "type", "string");
      json_set(o, "value", json_copy(m->text));
      json_push(args, o);
    }
    json_set(p, "args", args);
    json_set_int(p, "executionContextId", m->context);
    json_set_double(p, "timestamp", m->time);
    if (m->trace) {
      Json *t = json_copy(m->trace);
      if (!keeps_async(m->type) && json_get(t, "parent")) {
        /* only where to ask for what was before */
        json_remove(t, "parent");
        json_set(t, "parentId", stack_id(m->behind, NULL));
      }
      json_set(p, "stackTrace", t);
    }
    json_set(p, "context", json_copy(m->console));
    send_event(s, "Runtime.consoleAPICalled", p);
  } else if (m->kind == MESSAGE_EXCEPTION) {
    Json *d = json_object();
    json_set_double(p, "timestamp", m->time);
    json_set_int(d, "exceptionId", m->exception_id);
    json_set(d, "text", json_copy(m->text));
    json_set_int(d, "lineNumber", m->line > 0 ? m->line - 1 : 0);
    json_set_int(d, "columnNumber", m->col > 0 ? m->col - 1 : 0);
    if (m->script_id) json_set_id(d, "scriptId", m->script_id);
    if (m->url && m->url->len) json_set(d, "url", json_copy(m->url));
    json_set(d, "stackTrace", json_copy(m->trace));
    if (m->nargs && m->ctx && context_of(agent, m->ctx))
      json_set(
          d, "exception",
          wrap(
              s, m->ctx, m->args[0], "console",
              preview ? WRAP_PREVIEW : WRAP_ID));
    if (m->context) json_set_int(d, "executionContextId", m->context);
    if (m->details)
      json_set(d, "exceptionMetaData", json_copy(m->details));
    json_set(p, "exceptionDetails", d);
    send_event(s, "Runtime.exceptionThrown", p);
  } else {
    json_set(p, "reason", json_copy(m->text));
    json_set_int(p, "exceptionId", m->exception_id);
    send_event(s, "Runtime.exceptionRevoked", p);
  }
  if (--m->refs == 0) free_message(agent, m);
}

/* The older domain Console. */
static void report_to_console(Session *s, const Message *m) {
  const char *t = m->type, *level = "log";
  Json *j = json_object(), *p = json_object();
  if (m->kind != MESSAGE_CONSOLE) {
    json_free(j);
    json_free(p);
    return;
  }
  if (strcmp(t, "debug") == 0 || strcmp(t, "count") == 0 ||
      strcmp(t, "timeEnd") == 0)
    level = "debug";
  else if (strcmp(t, "error") == 0 || strcmp(t, "assert") == 0)
    level = "error";
  else if (strcmp(t, "warning") == 0)
    level = "warning";
  else if (strcmp(t, "info") == 0)
    level = "info";
  json_set_string(j, "source", "console-api");
  json_set_string(j, "level", level);
  json_set(j, "text", m->text ? json_copy(m->text) : json_string(""));
  if (m->url && m->url->len) json_set(j, "url", json_copy(m->url));
  if (m->line) json_set_int(j, "line", m->line);
  if (m->col) json_set_int(j, "column", m->col);
  json_set(p, "message", j);
  send_event(s, "Console.messageAdded", p);
}

static void drop_first_message(QJSCDPAgent *agent, int at) {
  Message *m = agent->messages[at];
  memmove(
      agent->messages + at, agent->messages + at + 1,
      sizeof(Message *) * (size_t)(--agent->nmessages - at));
  if (--m->refs == 0) free_message(agent, m);
}

static void clear_messages(QJSCDPAgent *agent, int group) {
  for (int i = agent->nmessages - 1; i >= 0; i--)
    if (i < agent->nmessages && agent->messages[i]->group == group)
      drop_first_message(agent, i);
  EACH_SESSION(s, agent, group) release_group(s, "console");
  for (int i = 0; i < agent->ncontexts; i++)
    if (agent->contexts[i]->group == group) {
      /* the counters start anew, the timers go on */
      Json *old = agent->contexts[i]->counters;
      for (const Json *e = old ? old->first : NULL, *next; e; e = next) {
        next = e->next;
        if (e->key && e->key[0] == 'c') json_remove(old, e->key);
      }
    }
}

/* As the program's strings have it: two bytes for each character. */
static size_t message_size(const Message *m) {
  return m->text ? m->text->len * 2 : 0;
}

/* Takes m. */
static void add_message(QJSCDPAgent *agent, Message *m) {
  const int group = m->group;
  enter(agent);
  m->refs = 1;
  if (m->kind == MESSAGE_CONSOLE && strcmp(m->type, "clear") == 0)
    clear_messages(agent, group);
  EACH_SESSION(s, agent, group) {
    if (s->console_enabled) report_to_console(s, m);
    if (s->runtime_enabled) report_message(s, m, true);
  }
  if (agent->keep_messages) {
    /* at most 1000 of them, and 10 MB of text */
    int n = 0;
    size_t size = message_size(m);
    for (int i = 0; i < agent->nmessages; i++)
      if (agent->messages[i]->group == group) {
        size += message_size(agent->messages[i]);
        n++;
      }
    for (int i = 0; i < agent->nmessages &&
                    (n >= 1000 || size > 10 * 1024 * 1024);)
      if (agent->messages[i]->group == group) {
        size -= message_size(agent->messages[i]);
        n--;
        drop_first_message(agent, i);
      } else {
        i++;
      }
    if (m->ctx && !context_of(agent, m->ctx)) forget_message_context(agent, m);
    if (grow(&agent->messages, agent->nmessages, sizeof(Message *))) {
      agent->messages[agent->nmessages++] = m;
      m->refs++;
    }
  }
  if (--m->refs == 0) free_message(agent, m);
  leave(agent);
}

/* The context goes: what the message held of it goes too. */
static void forget_message_context(QJSCDPAgent *agent, Message *m) {
  JSContext *ctx = m->ctx;
  const int n = m->nargs;
  m->ctx = NULL;
  m->context = 0;
  m->nargs = 0;
  if (!m->text || m->text->len == 0) {
    json_free(m->text);
    m->text = json_string("<message collected>");
  }
  for (int i = 0; i < n; i++) JS_FreeValueRT(agent->rt, m->args[i]);
  if (ctx) JS_FreeContext(ctx);
}

/* A value as console.log would print it, for the domain Console. */
static void put_value_text(
    QJSCDPAgent *agent, JSContext *ctx, DynBuf *b, JSValueConst v, int depth,
    bool nested) {
  Json *j = NULL;
  if (is_ending(agent)) return;
  if (nested && (JS_IsNull(v) || JS_IsUndefined(v))) return;
  if (JS_IsSymbol(v)) {
    j = symbol_text(ctx, v);
  } else if (JS_IsBigInt(v)) {
    j = bigint_text(ctx, v);
  } else if (JS_IsProxy(v)) {
    j = json_string("[object Proxy]");
  } else if (JS_IsArray(v)) {
    int64_t n = 0;
    JS_GetLength(ctx, v, &n);
    if (n > 10000 || depth > 32) return;
    for (int64_t i = 0; i < n && !is_ending(agent); i++) {
      JSValue e = JS_GetPropertyInt64(ctx, v, i);
      if (i) dbuf_putc(b, ',');
      if (JS_IsException(e)) drop_exception(ctx);
      else put_value_text(agent, ctx, b, e, depth + 1, true);
      JS_FreeValue(ctx, e);
    }
    return;
  } else if (
      JS_IsObject(v) && !JS_IsFunction(ctx, v) && !JS_IsDate(v) &&
      !JS_IsRegExp(v) && !JS_IsError(v) &&
      JS_GetDebugKind(v) != JS_DEBUG_KIND_WRAPPER &&
      JS_GetDebugKind(v) != JS_DEBUG_KIND_STRING_OBJECT) {
    j = json_string("[object Object]");
  } else {
    j = text_of(ctx, v);
  }
  if (j) dbuf_put(b, j->text, j->len);
  json_free(j);
}

/* What was thrown, as in "Uncaught X". */
static Json *exception_text(
    QJSCDPAgent *agent, JSContext *ctx, JSValueConst exception) {
  Json *text;
  if (JS_IsError(exception)) {
    text = error_text(agent, ctx, exception);
    char *stop = text ? strstr(text->text, "\n    at ") : NULL;
    if (stop) {
      *stop = 0;
      text->len = (size_t)(stop - text->text);
    }
    return text;
  }
  if (!JS_IsObject(exception)) return primitive_text(ctx, exception);
  DynBuf b;
  dbuf_init(&b);
  put_value_text(agent, ctx, &b, exception, 0, false);
  text = json_text(J_STRING, b.buf ? (char *)b.buf : "", b.size);
  dbuf_free(&b);
  return text;
}

/* `trace` is taken. `console`: the name of the console it was, or NULL. */
static void console_message(
    QJSCDPAgent *agent, JSContext *ctx, const char *type, int argc,
    JSValueConst *argv, Json *trace, const char *console) {
  Context *c = context_of(agent, ctx);
  Message *m = c ? calloc(1, sizeof(*m)) : NULL;
  DynBuf b;

  if (!m || agent->muted) {
    json_free(trace);
    free(m);
    return;
  }
  m->args = malloc(sizeof(JSValue) * (size_t)(argc + 1));
  m->kind = MESSAGE_CONSOLE;
  m->type = type;
  m->time = now_ms(agent);
  m->group = c->group;
  m->context = c->id;
  m->ctx = JS_DupContext(ctx);
  if (console) m->console = json_string(console);
  m->trace = trace;
  m->behind = running_stack(agent);
  const Json *frames = json_get(trace, "callFrames");
  if (frames && frames->first) {
    m->url = json_copy(json_get(frames->first, "url"));
    m->line = json_get_int(frames->first, "lineNumber", 0) + 1;
    m->col = json_get_int(frames->first, "columnNumber", 0) + 1;
  }
  bool wanted = agent->client.console_message != NULL || agent->keep_messages;
  /* the text asks the program for the names of its errors: it is made as V8 does */
  EACH_SESSION(s, agent, m->group) wanted |= s->console_enabled || s->runtime_enabled;
  dbuf_init(&b);
  for (int i = 0; i < argc && m->args; i++) {
    m->args[m->nargs++] = JS_DupValue(ctx, argv[i]);
    if (!wanted) continue;
    if (i) dbuf_putc(&b, ' ');
    put_value_text(agent, ctx, &b, argv[i], 0, false);
  }
  m->text = json_text(J_STRING, b.buf ? (char *)b.buf : "", b.size);
  dbuf_free(&b);
  if (agent->client.console_message && strcmp(type, "clear") != 0)
    agent->client.console_message(
        agent->client.opaque, ctx, type, json_text_of(m->text),
        json_text_of(m->url), m->line, m->col);
  add_message(agent, m);
}

static void report_formatter_error(
    Session *s, JSContext *ctx, const char *text) {
  QJSCDPAgent *agent = s->agent;
  Context *c = context_of(agent, ctx);
  Message *m = c ? calloc(1, sizeof(*m)) : NULL;
  if (!m) return;
  m->args = malloc(sizeof(JSValue));
  if (m->args) m->args[m->nargs++] = JS_NewString(ctx, text ? text : "");
  m->kind = MESSAGE_CONSOLE;
  m->type = "error";
  m->time = now_ms(agent);
  m->group = c->group;
  m->context = c->id;
  m->ctx = JS_DupContext(ctx);
  m->text = json_string(text);
  add_message(agent, m);
}

enum {
  CON_LOG, CON_DEBUG, CON_ERROR, CON_INFO, CON_WARN, CON_DIR, CON_DIRXML,
  CON_TABLE, CON_TRACE, CON_GROUP, CON_GROUP_COLLAPSED, CON_GROUP_END,
  CON_CLEAR, CON_COUNT, CON_COUNT_RESET, CON_ASSERT, CON_PROFILE,
  CON_PROFILE_END, CON_TIME, CON_TIME_LOG, CON_TIME_END, CON_TIME_STAMP
};

static const struct {
  const char *name, *type, *fallback;
} kConsole[] = {
    [CON_DEBUG] = {"debug", "debug", NULL},
    [CON_ERROR] = {"error", "error", NULL},
    [CON_INFO] = {"info", "info", NULL},
    [CON_LOG] = {"log", "log", NULL},
    [CON_WARN] = {"warn", "warning", NULL},
    [CON_DIR] = {"dir", "dir", NULL},
    [CON_DIRXML] = {"dirxml", "dirxml", NULL},
    [CON_TABLE] = {"table", "table", NULL},
    [CON_TRACE] = {"trace", "trace", "console.trace"},
    [CON_GROUP] = {"group", "startGroup", "console.group"},
    [CON_GROUP_COLLAPSED] =
        {"groupCollapsed", "startGroupCollapsed", "console.groupCollapsed"},
    [CON_GROUP_END] = {"groupEnd", "endGroup", "console.groupEnd"},
    [CON_CLEAR] = {"clear", "clear", "console.clear"},
    [CON_COUNT] = {"count", "count", NULL},
    [CON_COUNT_RESET] = {"countReset", "warning", NULL},
    [CON_ASSERT] = {"assert", "assert", "console.assert"},
    [CON_PROFILE] = {"profile", "profile", NULL},
    [CON_PROFILE_END] = {"profileEnd", "profileEnd", NULL},
    [CON_TIME] = {"time", "warning", NULL},
    [CON_TIME_LOG] = {"timeLog", "log", NULL},
    [CON_TIME_END] = {"timeEnd", "timeEnd", NULL},
    [CON_TIME_STAMP] = {"timeStamp", NULL, NULL},
};

static Json *console_trace(QJSCDPAgent *agent, JSContext *ctx, bool all) {
  int max = 1;
  bool full = false;
  Context *c = context_of(agent, ctx);
  if (!c) return NULL; /* a conversion of a label ended it */
  EACH_SESSION(s, agent, c->group)
    if (s->runtime_enabled) full = true;
  if (full) max = trace_limit(agent);
  if (all) max = 200; /* console.trace() was asked for it */
  return stack_trace(agent, ctx, 0, max, true);
}

/* Replaces the arguments that the specifiers in the first one name by what they make of them. The first one stays as it is, and so do the arguments
   of the specifiers that only the frontend knows. A text put in with %s can have specifiers itself. False: an exception is pending. */
static bool convert_arguments(JSContext *ctx, int argc, JSValue *args) {
  struct Format {
    const char *text;
    size_t at;
  } *open = malloc(sizeof(*open) * (size_t)argc);
  int n = 0, next = 1;
  bool ok = open != NULL;

  if (ok) {
    open[0] = (struct Format){JS_ToCString(ctx, args[0]), 0};
    ok = open[0].text != NULL;
    n = ok;
  }
  while (ok && n > 0 && next < argc) {
    struct Format *f = &open[n - 1];
    const char *found = strchr(f->text + f->at, '%');
    if (!found || !found[1]) {
      JS_FreeCString(ctx, f->text);
      n--;
      continue;
    }
    const char what = found[1];
    f->at = (size_t)(found - f->text) + 1;
    if (!strchr("dfiscoO_%", what)) continue;
    f->at++;
    if (what == '%') continue;
    if (strchr("dfis", what)) {
      JSValue made = JS_ConvertDebugFormat(ctx, args[next], what);
      ok = !JS_IsException(made);
      if (!ok) break;
      JS_FreeValue(ctx, args[next]);
      args[next] = made;
      if (what == 's') {
        const char *text = JS_ToCString(ctx, made);
        ok = text != NULL;
        if (ok) open[n++] = (struct Format){text, 0};
      }
    }
    next++;
  }
  while (n > 0) JS_FreeCString(ctx, open[--n].text);
  free(open);
  return ok;
}

/* `number`: that of the console, 0 for the one the program has. `console`: what the messages call it. */
static JSValue run_console(
    JSContext *ctx, int argc, JSValueConst *argv, int which, int number,
    const char *console) {
  QJSCDPAgent *agent = agent_of(ctx);
  Context *c = agent ? context_of(agent, ctx) : NULL;
  JSValue made = JS_UNDEFINED, out = JS_UNDEFINED;
  JSValueConst one[1];
  const char *type = kConsole[which].type;
  Json *label = NULL;
  char *text = NULL;
  JSValue *converted = NULL;
  int nconverted = 0;

  if (!c) return JS_UNDEFINED;
  enter(agent);
  switch (which) {
    case CON_ASSERT:
      if (argc > 0 && JS_ToBool(ctx, argv[0]) > 0) goto done;
      if (argc > 0) argc--, argv++;
      break;
    case CON_COUNT:
    case CON_COUNT_RESET:
    case CON_TIME:
    case CON_TIME_LOG:
    case CON_TIME_END:
    case CON_PROFILE:
    case CON_PROFILE_END:
    case CON_TIME_STAMP:
      if (argc > 0 && !JS_IsUndefined(argv[0])) {
        JSValue shown = JS_ToString(ctx, argv[0]);
        if (JS_IsException(shown)) {
          out = shown;
          goto done;
        }
        label = text_of_free(ctx, shown);
        /* the conversion can have ended the context */
        c = context_of(agent, ctx);
        if (!label || !c) goto done;
      } else {
        label = json_string("default");
      }
      break;
    default: break;
  }
  if ((which <= CON_WARN || which == CON_TRACE || which == CON_GROUP || which == CON_GROUP_COLLAPSED || which == CON_ASSERT) &&
      argc > 1 && JS_IsString(argv[0]) && (converted = malloc(sizeof(JSValue) * (size_t)argc))) {
    while (nconverted < argc) {
      converted[nconverted] = JS_DupValue(ctx, argv[nconverted]);
      nconverted++;
    }
    argv = vc(converted);
    if (!convert_arguments(ctx, argc, converted)) {
      out = JS_EXCEPTION;
      goto done;
    }
    c = context_of(agent, ctx);
    if (!c) goto done;
  }
  if (which == CON_PROFILE || which == CON_PROFILE_END) {
    Json *here = stack_trace(agent, ctx, 0, 1, false); /* a profile belongs to a place */
    if (here)
      console_profile(
          agent, ctx, which == CON_PROFILE,
          argc > 0 && !JS_IsUndefined(argv[0]) ? json_text_of(label) : "default");
    json_free(here);
    goto done;
  }
  if (which == CON_TIME_STAMP) goto done;
  if (label) {
    const bool counts = which == CON_COUNT || which == CON_COUNT_RESET;
    char *key = text_format("%c%d:%s", counts ? 'c' : 't', number, json_text_of(label));
    const Json *old = json_get(c->counters, key);
    if (which == CON_COUNT) {
      const int n = old ? atoi(old->text) + 1 : 1;
      text = text_format("%s: %d", json_text_of(label), n);
      char num[16];
      snprintf(num, sizeof(num), "%d", n);
      json_put(c->counters, key, json_text(J_RAW, num, strlen(num)));
    } else if (which == CON_COUNT_RESET) {
      if (old)
        json_remove(c->counters, key);
      else
        text = text_format(
            "Count for '%s' does not exist", json_text_of(label));
    } else if (which == CON_TIME) {
      if (old) {
        text = text_format("Timer '%s' already exists", json_text_of(label));
      } else {
        char num[40];
        snprintf(num, sizeof(num), "%.17g", now_ms(agent));
        json_set(c->counters, key, json_text(J_RAW, num, strlen(num)));
      }
    } else if (!old) {
      text = text_format("Timer '%s' does not exist", json_text_of(label));
      type = "warning";
    } else {
      JSValue ms =
          JS_NewFloat64(ctx, now_ms(agent) - strtod(old->text, NULL));
      Json *t = text_of(ctx, ms);
      JS_FreeValue(ctx, ms);
      text = text_format("%s: %s ms", json_text_of(label), json_text_of(t));
      json_free(t);
      if (which == CON_TIME_END) json_remove(c->counters, key);
    }
    free(key);
    if (!text) goto done;
    made = JS_NewString(ctx, text);
    if (which == CON_TIME_LOG && old && argc > 1) {
      JSValueConst *all = malloc(sizeof(JSValueConst) * (size_t)argc);
      if (all) {
        all[0] = made;
        for (int i = 1; i < argc; i++) all[i] = argv[i];
        console_message(
            agent, ctx, type, argc, all, console_trace(agent, ctx, false),
            console);
      }
      free(all);
      goto done;
    }
    argc = 1;
    one[0] = made;
    argv = one;
  } else if (argc == 0) {
    if (!kConsole[which].fallback) goto done;
    made = JS_NewString(ctx, kConsole[which].fallback);
    argc = 1;
    one[0] = made;
    argv = one;
  }
  console_message(
      agent, ctx, type, argc, argv,
      which == CON_TIME_END ? stack_trace(agent, ctx, 0, 1, false)
                            : console_trace(agent, ctx, which == CON_TRACE),
      console);
  if (which == CON_ASSERT && !is_ending(agent)) assert_failed(agent, ctx);
done:
  while (nconverted > 0) JS_FreeValue(ctx, converted[--nconverted]);
  free(converted);
  free(text);
  json_free(label);
  JS_FreeValue(ctx, made);
  if (is_ending(agent)) {
    JS_FreeValue(ctx, out);
    out = throw_ending(ctx);
  }
  leave(agent);
  return out;
}

static JSValue console_call(
    JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv,
    int which) {
  (void)this_val;
  return run_console(ctx, argc, argv, which, 0, NULL);
}

JSValue qjs_cdp_console_call(JSContext *ctx, const char *method, int argc, JSValueConst *argv) {
  for (int i = 0; i < countof(kConsole); i++)
    if (kConsole[i].name && strcmp(kConsole[i].name, method) == 0) return run_console(ctx, argc, argv, i, 0, NULL);
  return JS_UNDEFINED;
}

/* The functions of a console that console.context() made. data: [number, name] */
static JSValue named_console_call(
    JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv,
    int which, JSValueConst *data) {
  int32_t number = 0;
  (void)this_val;
  JS_ToInt32(ctx, &number, data[0]);
  Json *name = text_of(ctx, data[1]);
  JSValue r = run_console(ctx, argc, argv, which, number, json_text_of(name));
  json_free(name);
  return r;
}

static JSValue memory_get(
    JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
  QJSCDPAgent *agent = agent_of(ctx);
  (void)this_val, (void)argc, (void)argv;
  if (agent && agent->client.memory_info)
    return agent->client.memory_info(agent->client.opaque, ctx);
  JSMemoryUsage u;
  JS_ComputeMemoryUsage(JS_GetRuntime(ctx), &u);
  JSValue o = JS_NewObject(ctx);
  JS_SetPropertyStr(
      ctx, o, "jsHeapSizeLimit", JS_NewInt64(ctx, u.malloc_limit));
  JS_SetPropertyStr(
      ctx, o, "totalJSHeapSize", JS_NewInt64(ctx, u.malloc_size));
  JS_SetPropertyStr(
      ctx, o, "usedJSHeapSize", JS_NewInt64(ctx, u.memory_used_size));
  return o;
}

static JSValue memory_set(
    JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
  (void)ctx, (void)this_val, (void)argc, (void)argv;
  return JS_UNDEFINED;
}

/* As with every function that is not of the language, stacks do not show it. */
static JSValue host_function(JSContext *ctx, JSCFunction *func, const char *name, int length) {
  JSValue f = JS_NewCFunction(ctx, func, name, length);
  JS_HideFromStacks(f);
  return f;
}

/* console.createTask(name).run(f) */
static JSValue task_run(
    JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
  QJSCDPAgent *agent = agent_of(ctx);
  if (argc < 1 || !JS_IsFunction(ctx, argv[0]))
    return JS_ThrowErrorMessage(ctx, "First argument must be a function.");
  JSValue number =
      JS_IsObject(this_val) && agent
          ? private_number(agent, ctx, this_val, agent->stack_key)
          : JS_UNDEFINED;
  if (JS_IsUndefined(number)) return JS_ThrowTypeError(ctx, "Illegal invocation");
  uint32_t id = 0;
  JS_ToUint32(ctx, &id, number);
  if (agent->async_depth) begin_running(agent, id);
  JSValue r = JS_Call(ctx, argv[0], JS_UNDEFINED, 0, NULL);
  if (agent->async_depth) end_running(agent);
  return r;
}

static JSValue create_task(
    JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
  QJSCDPAgent *agent = agent_of(ctx);
  (void)this_val;
  Json *name = argc > 0 && JS_IsString(argv[0]) ? text_of(ctx, argv[0]) : NULL;
  if (!agent || !name || name->len == 0) {
    json_free(name);
    return JS_ThrowErrorMessage(
        ctx, "First argument must be a non-empty string.");
  }
  const uint32_t id =
      agent->async_depth
          ? record_stack(agent, ctx, NULL, copy_string(name->text), 0)
          : 0;
  json_free(name);
  JSValue o = JS_NewObject(ctx);
  need_stack_key(agent, ctx);
  JSAtom key = JS_ValueToAtom(ctx, agent->stack_key);
  JS_DefinePropertyValue(ctx, o, key, JS_NewUint32(ctx, id), 0);
  JS_FreeAtom(ctx, key);
  JS_DefinePropertyValueStr(
      ctx, o, "run", host_function(ctx, task_run, "run", 1), JS_PROP_C_W_E);
  return o;
}

static const uint8_t kConsoleOrder[] = {
    CON_DEBUG, CON_ERROR, CON_INFO, CON_LOG, CON_WARN, CON_DIR, CON_DIRXML,
    CON_TABLE, CON_TRACE, CON_GROUP, CON_GROUP_COLLAPSED, CON_GROUP_END,
    CON_CLEAR, CON_COUNT, CON_COUNT_RESET, CON_ASSERT, CON_PROFILE,
    CON_PROFILE_END, CON_TIME, CON_TIME_LOG, CON_TIME_END, CON_TIME_STAMP};

/* An object that is no plain one: its prototype is empty, and belongs to it alone. */
static JSValue console_object(JSContext *ctx) {
  JSValue proto = JS_NewObject(ctx);
  JSValue console = JS_IsException(proto) ? JS_EXCEPTION : JS_NewObjectProto(ctx, proto);
  JS_FreeValue(ctx, proto);
  return console;
}

static JSValue console_context(
    JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
  QJSCDPAgent *agent = agent_of(ctx);
  JSValue shown = argc > 0 && !JS_IsUndefined(argv[0]) ? JS_ToString(ctx, argv[0])
                                                       : JS_NewString(ctx, "anonymous");
  (void)this_val;
  if (JS_IsException(shown) || !agent) return shown;
  Json *name = text_of_free(ctx, shown);
  const int number = ++agent->last_console;
  char *text = text_format("%s#%d", json_text_of(name), number);
  JSValue data[2] = {JS_NewInt32(ctx, number), JS_NewString(ctx, text ? text : "")};
  JSValue console = console_object(ctx);
  bool ok = !JS_IsException(console);
  free(text);
  json_free(name);
  for (size_t i = 0; ok && i < countof(kConsoleOrder); i++) {
    const int k = kConsoleOrder[i];
    JSValue f = JS_NewCFunctionData(ctx, named_console_call, 0, k, 2, vc(data));
    ok = !JS_IsException(f) &&
         JS_DefinePropertyValueStr(ctx, f, "name", JS_NewString(ctx, kConsole[k].name), JS_PROP_CONFIGURABLE) >= 0;
    if (ok) ok = JS_DefinePropertyValueStr(ctx, console, kConsole[k].name, f, JS_PROP_C_W_E) >= 0;
    else JS_FreeValue(ctx, f);
  }
  JS_FreeValue(ctx, data[0]);
  JS_FreeValue(ctx, data[1]);
  if (ok) return console;
  JS_FreeValue(ctx, console);
  return JS_EXCEPTION;
}

bool qjs_cdp_add_console(QJSCDPAgent *agent, JSContext *ctx) {
  JSValue global = JS_GetGlobalObject(ctx);
  JSValue console = console_object(ctx);
  bool ok = !JS_IsException(console) && context_of(agent, ctx);

  for (size_t i = 0; ok && i < countof(kConsoleOrder); i++) {
    const int k = kConsoleOrder[i];
    ok = JS_DefinePropertyValueStr(
             ctx, console, kConsole[k].name,
             JS_NewCFunctionMagic(
                 ctx, console_call, kConsole[k].name, 0,
                 JS_CFUNC_generic_magic, k),
             JS_PROP_C_W_E) >= 0;
  }
  if (ok)
    ok = JS_DefinePropertyValueStr(
             ctx, console, "context",
             JS_NewCFunction(ctx, console_context, "context", 1),
             JS_PROP_C_W_E) >= 0;
  if (ok) {
    JSValue symbols = JS_GetPropertyStr(ctx, global, "Symbol");
    JSValue tag = JS_GetPropertyStr(ctx, symbols, "toStringTag");
    JSAtom atom = JS_ValueToAtom(ctx, tag);
    if (JS_IsSymbol(tag))
      ok = JS_DefinePropertyValue(ctx, console, atom, JS_NewString(ctx, "console"), JS_PROP_CONFIGURABLE) >= 0;
    JS_FreeAtom(ctx, atom);
    JS_FreeValue(ctx, tag);
    JS_FreeValue(ctx, symbols);
  }
  if (ok) {
    JSAtom memory = JS_NewAtom(ctx, "memory");
    ok = JS_DefinePropertyGetSet(
             ctx, console, memory,
             JS_NewCFunction(ctx, memory_get, "get memory", 0),
             JS_NewCFunction(ctx, memory_set, "set memory", 1),
             JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE) >= 0;
    JS_FreeAtom(ctx, memory);
  }
  if (ok)
    ok = JS_DefinePropertyValueStr(
             ctx, console, "createTask",
             host_function(ctx, create_task, "createTask", 1),
             JS_PROP_C_W_E) >= 0;
  if (ok)
    ok = JS_DefinePropertyValueStr(
             ctx, global, "console", console,
             JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE) >= 0;
  else
    JS_FreeValue(ctx, console);
  if (!ok && JS_HasException(ctx)) drop_exception(ctx);
  JS_FreeValue(ctx, global);
  return ok;
}

/* ---- the functions of the command line ---- */

enum {
  CMD_KEYS, CMD_VALUES, CMD_DEBUG, CMD_UNDEBUG, CMD_MONITOR, CMD_UNMONITOR,
  CMD_INSPECT, CMD_COPY, CMD_QUERY, CMD_LAST, CMD_NODE0, CMD_NODE1, CMD_NODE2,
  CMD_NODE3, CMD_NODE4
};

static const struct {
  const char *name;
  bool getter; /* the name stands for a value, not for a function */
} kCommands[] = {
    [CMD_KEYS] = {"keys", false},       [CMD_VALUES] = {"values", false},
    [CMD_DEBUG] = {"debug", false},     [CMD_UNDEBUG] = {"undebug", false},
    [CMD_MONITOR] = {"monitor", false}, [CMD_UNMONITOR] = {"unmonitor", false},
    [CMD_INSPECT] = {"inspect", false}, [CMD_COPY] = {"copy", false},
    [CMD_QUERY] = {"queryObjects", false},
    [CMD_LAST] = {"$_", true},          [CMD_NODE0] = {"$0", true},
    [CMD_NODE1] = {"$1", true},         [CMD_NODE2] = {"$2", true},
    [CMD_NODE3] = {"$3", true},         [CMD_NODE4] = {"$4", true},
};

static JSValue run_command(
    Session *s, Context *c, JSContext *ctx, int argc, JSValueConst *argv,
    int which) {
  QJSCDPAgent *agent = s->agent;
  JSValueConst v = argc > 0 ? argv[0] : JS_UNDEFINED;
  JSPropertyEnum *names;
  uint32_t n;

  switch (which) {
    case CMD_KEYS:
    case CMD_VALUES: {
      JSValue list = JS_NewArray(ctx);
      if (!JS_IsObject(v)) return list;
      if (JS_GetOwnPropertyNames(
              ctx, &names, &n, v, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) <
          0) {
        JS_FreeValue(ctx, list);
        return JS_EXCEPTION;
      }
      for (uint32_t i = 0; i < n && !is_ending(agent); i++) {
        JSValue e = which == CMD_KEYS ? JS_AtomToString(ctx, names[i].atom)
                                      : JS_GetProperty(ctx, v, names[i].atom);
        if (JS_IsException(e)) {
          JS_FreePropertyEnum(ctx, names, n);
          JS_FreeValue(ctx, list);
          return e;
        }
        JS_DefinePropertyValueUint32(ctx, list, i, e, JS_PROP_C_W_E);
      }
      JS_FreePropertyEnum(ctx, names, n);
      return list;
    }
    case CMD_DEBUG:
    case CMD_UNDEBUG:
    case CMD_MONITOR:
    case CMD_UNMONITOR:
      command_breakpoint(
          s, ctx, v, which == CMD_DEBUG || which == CMD_MONITOR,
          which == CMD_MONITOR || which == CMD_UNMONITOR,
          argc > 1 ? argv[1] : JS_UNDEFINED);
      return JS_UNDEFINED;
    case CMD_INSPECT:
    case CMD_COPY:
    case CMD_QUERY: {
      JSValue proto = JS_UNDEFINED;
      Json *hints = json_object();
      if (argc < 1) {
        json_free(hints);
        return JS_UNDEFINED;
      }
      if (which == CMD_COPY) json_set_bool(hints, "copyToClipboard", true);
      if (which == CMD_QUERY) {
        json_set_bool(hints, "queryObjects", true);
        if (JS_IsFunction(ctx, v)) {
          proto = JS_GetPropertyStr(ctx, v, "prototype");
          if (JS_IsException(proto)) {
            json_free(hints);
            return proto;
          }
          if (JS_IsObject(proto)) v = proto;
        }
      }
      if (which == CMD_INSPECT && argc > 1 && JS_IsObject(argv[1])) {
        JSValue focus = JS_GetPropertyStr(ctx, argv[1], "focus");
        if (JS_IsBool(focus) && !JS_ToBool(ctx, focus))
          json_set_bool(hints, "omitFocus", true);
        if (JS_IsException(focus)) {
          json_free(hints);
          return focus;
        }
        JS_FreeValue(ctx, focus);
      }
      if (s->dead || context_of(agent, ctx) != c) {
        json_free(hints);
        JS_FreeValue(ctx, proto);
        return JS_UNDEFINED;
      }
      if (s->runtime_enabled) {
        Json *p = json_object();
        json_set(p, "object", wrap(s, ctx, v, "", WRAP_ID));
        json_set(p, "hints", hints);
        json_set_int(p, "executionContextId", c->id);
        send_event(s, "Runtime.inspectRequested", p);
      } else {
        json_free(hints);
      }
      JS_FreeValue(ctx, proto);
      return which == CMD_INSPECT ? JS_DupValue(ctx, v) : JS_UNDEFINED;
    }
    case CMD_LAST:
      if (argc > 0) return JS_UNDEFINED;
      return shown_last(s, c);
    default: {
      const int k = which - CMD_NODE0;
      if (k < s->ninspected)
        return JS_DupValue(ctx, s->inspected[k]);
      return JS_UNDEFINED;
    }
  }
}

static JSValue command_call(
    JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv,
    int which, JSValueConst *data) {
  QJSCDPAgent *agent;
  int32_t number = 0;
  (void)this_val;

  JS_ToInt32(ctx, &number, data[0]);
  Session *s = session_by_number(ctx, number, &agent);
  Context *c = s ? context_of(agent, ctx) : NULL;
  if (!c) return JS_UNDEFINED;
  enter(agent); /* what the command asks the program can end the session */
  JSValue r = run_command(s, c, ctx, argc, argv, which);
  if (is_ending(agent)) {
    JS_FreeValue(ctx, r);
    r = throw_ending(ctx);
  }
  leave(agent);
  return r;
}

/* Hands out a function of the command line. If that one does something (magic 0) this counts as doing it already. */
static JSValue command_get(
    JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv,
    int magic, JSValueConst *data) {
  (void)this_val, (void)argc, (void)argv, (void)magic;
  return JS_DupValue(ctx, data[0]);
}

/* The program gives the name a value of its own, which stays. data: [name] */
static JSValue command_set(
    JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv,
    int magic, JSValueConst *data) {
  (void)this_val, (void)magic;
  JSValue global = JS_GetGlobalObject(ctx);
  JSAtom name = JS_ValueToAtom(ctx, data[0]);
  const int r = JS_DefinePropertyValue(
      ctx, global, name, argc > 0 ? JS_DupValue(ctx, argv[0]) : JS_UNDEFINED, JS_PROP_C_W_E);
  JS_FreeAtom(ctx, name);
  JS_FreeValue(ctx, global);
  return r < 0 ? JS_EXCEPTION : JS_UNDEFINED;
}

/* The functions of the command line that only show something. */
static bool command_is_quiet(JSContext *ctx, JSValueConst func, void *native,
                             int magic, void *opaque) {
  (void)ctx, (void)func, (void)opaque;
  return (native == (void *)command_get && magic) ||
         (native == (void *)command_call &&
          (magic == CMD_KEYS || magic == CMD_VALUES || magic >= CMD_LAST));
}

/* Runs up to end_quiet() what may change nothing. */
static void begin_quiet(QJSCDPAgent *agent) {
  JS_SetDebugQuietFilter(agent->rt, command_is_quiet, agent);
  JS_SetDebugSideEffects(agent->rt, false);
  agent->no_effect = true;
}

/* True: a change was tried. Its exception is dropped. */
static bool stop_quiet(QJSCDPAgent *agent, JSContext *ctx) {
  agent->no_effect = false;
  if (!JS_SetDebugSideEffects(agent->rt, true)) return false;
  if (JS_HasException(ctx)) drop_exception(ctx);
  return true;
}

/* Returns `v`, or the error of a change that was tried. */
static JSValue end_quiet(QJSCDPAgent *agent, JSContext *ctx, JSValue v) {
  if (!stop_quiet(agent, ctx)) return v;
  JS_FreeValue(ctx, v);
  throw_effect(agent, ctx);
  return JS_EXCEPTION;
}

static bool command_acts(JSContext *ctx, JSAtom name) {
  static const char *const quiet[] = {
      "dir", "dirxml", "profile", "profileEnd", "clear", "table", "keys", "values"};
  const char *text = JS_AtomToCString(ctx, name);
  bool acts = true;
  for (size_t i = 0; text && i < countof(quiet); i++) acts &= strcmp(quiet[i], text) != 0;
  JS_FreeCString(ctx, text);
  return acts;
}

#define NO_COMMANDS "Failed to install command line API"

/* Puts the functions on the global object, where the program has nothing of that name. Returns what was put there: the getters by name.
   `quiet`: for an evaluation that may change nothing. An exception, which is not pending: a function in strict mode is at work, and the
   global object takes nothing. */
static JSValue install_commands(Session *s, JSContext *ctx, bool quiet) {
  JSValue global = JS_GetGlobalObject(ctx);
  JSValue added, api;
  JSPropertyEnum *names;
  uint32_t n = 0;
  static const uint8_t of_console[] = {CON_DIR,         CON_DIRXML, CON_PROFILE,
                                       CON_PROFILE_END, CON_CLEAR,  CON_TABLE};

  if (JS_IsExtensible(ctx, global) == 0) {
    JSDebugFrameInfo f;
    int level = 0;
    while (JS_GetFrameInfoAtLevel(ctx, level, &f) == 0 && f.is_native) level++;
    JS_FreeValue(ctx, global);
    return f.is_strict ? JS_EXCEPTION : JS_UNDEFINED;
  }
  added = JS_NewObjectProto(ctx, JS_NULL);
  api = JS_NewObjectProto(ctx, JS_NULL);
  for (size_t i = 0; i < countof(of_console); i++) {
    const int k = of_console[i];
    JS_DefinePropertyValueStr(
        ctx, api, kConsole[k].name,
        JS_NewCFunctionMagic(ctx, console_call, kConsole[k].name, 0, JS_CFUNC_generic_magic, k),
        JS_PROP_C_W_E);
  }
  JSValue number = JS_NewInt32(ctx, s->number);
  for (size_t i = 0; i < countof(kCommands); i++) {
    JSValue f = JS_NewCFunctionData(ctx, command_call, 1, (int)i, 1, vc(&number));
    if (!kCommands[i].getter) {
      JS_DefinePropertyValueStr(
          ctx, f, "name", JS_NewString(ctx, kCommands[i].name),
          JS_PROP_CONFIGURABLE);
      JS_DefinePropertyValueStr(ctx, api, kCommands[i].name, f, JS_PROP_C_W_E);
    } else {
      JSAtom a = JS_NewAtom(ctx, kCommands[i].name);
      JS_DefinePropertyGetSet(
          ctx, api, a, f, JS_UNDEFINED, JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
      JS_FreeAtom(ctx, a);
    }
  }
  if (s->agent->client.command_line_api) {
    /* a pause that was asked for is for the program */
    s->agent->quiet++;
    s->agent->client.command_line_api(s->agent->client.opaque, ctx, api);
    s->agent->quiet--;
  }
  if (JS_GetOwnPropertyNames(ctx, &names, &n, api, JS_GPN_STRING_MASK) == 0) {
    for (uint32_t i = 0; i < n; i++) {
      JSPropertyDescriptor d;
      const JSAtom a = names[i].atom;
      /* the prototypes of the global object can be the program's */
      if (JS_GetOwnProperty(ctx, NULL, global, a) != 0) continue;
      if (JS_GetOwnProperty(ctx, &d, api, a) <= 0) continue;
      if (!(d.flags & JS_PROP_GETSET))
        d.getter = JS_NewCFunctionData(
            ctx, command_get, 0, !quiet || !command_acts(ctx, a), 1, vc(&d.value));
      if (!JS_IsFunction(ctx, d.setter)) {
        JSValue name = JS_AtomToString(ctx, a);
        JS_FreeValue(ctx, d.setter);
        d.setter = JS_NewCFunctionData(ctx, command_set, 1, 0, 1, vc(&name));
        JS_FreeValue(ctx, name);
      }
      JS_DefinePropertyValue(
          ctx, added, a, JS_DupValue(ctx, d.getter), JS_PROP_C_W_E);
      JS_DefinePropertyGetSet(ctx, global, a, d.getter, d.setter, JS_PROP_CONFIGURABLE);
      JS_FreeValue(ctx, d.value);
    }
    JS_FreePropertyEnum(ctx, names, n);
  }
  if (JS_HasException(ctx)) drop_exception(ctx);
  JS_FreeValue(ctx, api);
  JS_FreeValue(ctx, global);
  return added;
}

static void remove_commands(JSContext *ctx, JSValue added) {
  JSPropertyEnum *names;
  uint32_t n = 0;
  JSValue exc = JS_HasException(ctx) ? JS_GetException(ctx) : JS_UNINITIALIZED;
  JSValue global = JS_GetGlobalObject(ctx);
  if (JS_IsObject(added) &&
      JS_GetOwnPropertyNames(ctx, &names, &n, added, JS_GPN_STRING_MASK) ==
          0) {
    for (uint32_t i = 0; i < n; i++) {
      JSPropertyDescriptor d;
      JSValue mark = JS_GetProperty(ctx, added, names[i].atom);
      if (JS_GetOwnProperty(ctx, &d, global, names[i].atom) > 0) {
        /* the program may have put its own there meanwhile */
        const bool same = (d.flags & JS_PROP_GETSET) && JS_IsStrictEqual(ctx, d.getter, mark);
        JS_FreeValue(ctx, d.value);
        JS_FreeValue(ctx, d.getter);
        JS_FreeValue(ctx, d.setter);
        if (same) JS_DeleteProperty(ctx, global, names[i].atom, 0);
      }
      JS_FreeValue(ctx, mark);
    }
    JS_FreePropertyEnum(ctx, names, n);
  }
  JS_FreeValue(ctx, global);
  JS_FreeValue(ctx, added);
  if (JS_HasException(ctx)) drop_exception(ctx);
  if (!JS_IsUninitialized(exc)) JS_Throw(ctx, exc);
}

/* ---- the methods ---- */

static void runtime_enable(Session *s, int id, const Json *params) {
  (void)params;
  QJSCDPAgent *agent = s->agent;
  if (!s->runtime_enabled) {
    s->runtime_enabled = true;
    s->stack_size = 200;
    watch_exceptions(agent);
    for (int i = 0; i < agent->ncontexts; i++)
      if (agent->contexts[i]->group == s->group)
        report_context(s, agent->contexts[i]);
    for (int i = 0; i < agent->nmessages && !s->dead; i++)
      if (agent->messages[i]->group == s->group)
        report_message(s, agent->messages[i], false);
  }
  if (id >= 0) send_result(s, id, NULL);
}

static void runtime_disable(Session *s, int id, const Json *params) {
  (void)params;
  if (s->runtime_enabled && !s->shared) {
    s->runtime_enabled = false;
    s->custom_formatters = false;
    s->nreported = 0;
    s->stack_size = -1;
    json_free(s->bindings);
    s->bindings = json_array();
    for (int i = 0; i < s->ncompiled; i++) {
      JS_FreeValueRT(s->agent->rt, s->compiled[i].func);
      JS_FreeContext(s->compiled[i].ctx);
    }
    s->ncompiled = 0;
    watch_exceptions(s->agent);
    if (!s->debugger_enabled) set_async_depth(s, 0);
  }
  if (id >= 0) send_result(s, id, NULL);
}

static void runtime_evaluate(Session *s, int id, const Json *params) {
  QJSCDPAgent *agent = s->agent;
  const char *text = json_get_string(params, "expression");
  const char *group = json_get_string(params, "objectGroup");
  Context *c = wanted_context(s, id, params, "contextId");
  WrapOptions opt;
  if (!c || !read_wrap_options(s, id, params, &opt)) return;
  JSContext *ctx = JS_DupContext(c->ctx);
  const bool silent = json_is_true(params, "silent");
  const bool no_effect = json_is_true(params, "throwOnSideEffect");
  const bool quiet = no_effect || json_is_true(params, "disableBreaks");
  const bool repl = json_is_true(params, "replMode");
  const Json *csp = json_get(params, "allowUnsafeEvalBlockedByCSP");
  const bool codegen = !csp || json_is_true(params, "allowUnsafeEvalBlockedByCSP");
  const double timeout = json_get_double(params, "timeout", -1);
  JSValue commands = JS_UNDEFINED, v;

  if (json_is_true(params, "includeCommandLineAPI") && s->trusted) {
    /* the client may run code of its own for that: a pause that was asked for is for the expression */
    agent->quiet++;
    commands = install_commands(s, ctx, no_effect);
    agent->quiet--;
  }
  if (JS_IsException(commands)) {
    JS_FreeContext(ctx);
    send_error(s, id, NO_COMMANDS);
    return;
  }
  agent->quiet += quiet;
  agent->muted += silent;
  agent->silent += silent;
  if (timeout >= 0) start_timeout(agent, timeout);
  int flags = JS_EVAL_TYPE_GLOBAL;
  if (repl) flags |= JS_EVAL_FLAG_ASYNC | JS_EVAL_FLAG_REPL;
  if (no_effect) begin_quiet(agent);
  if (repl) JS_SetDebugPrivateNames(agent->rt, true);
  if (codegen) JS_SetDebugCodegen(agent->rt, true);
  v = JS_Eval(ctx, text, strlen(text), "", flags);
  if (codegen) JS_SetDebugCodegen(agent->rt, false);
  JS_SetDebugPrivateNames(agent->rt, false);
  if (no_effect) v = end_quiet(agent, ctx, v);
  if (!no_effect && !JS_IsException(v)) run_jobs(agent);
  if (timeout >= 0) stop_timeout(agent);
  agent->silent -= silent;
  agent->muted -= silent;
  agent->quiet -= quiet;
  remove_commands(ctx, commands);
  if (s->dead || !context_of(agent, ctx)) {
    if (JS_IsException(v)) drop_exception(ctx);
    JS_FreeValue(ctx, v);
    if (!s->dead) send_error(s, id, "Cannot find context with specified id");
  } else if (
      !JS_IsException(v) && (repl || json_is_true(params, "awaitPromise"))) {
    if (no_effect) {
      if (JS_IsPromise(v) && JS_PromiseState(ctx, v) == JS_PROMISE_FULFILLED) {
        JSValue r = JS_PromiseResult(ctx, v);
        JS_FreeValue(ctx, v);
        v = r;
        if (repl) {
          r = JS_GetPropertyStr(ctx, v, "value");
          JS_FreeValue(ctx, v);
          v = r;
        }
      } else {
        JS_FreeValue(ctx, v);
        throw_effect(agent, ctx);
        v = JS_EXCEPTION;
      }
      agent->answer_quietly = true;
      send_evaluation(s, id, ctx, v, group, &opt);
    } else {
      wait_for(s, id, ctx, v, group, &opt, repl);
      if (agent->waiting && agent->waiting->id == id && agent->waiting->session == s) agent->waiting->silent = silent;
      run_jobs(agent);
    }
  } else if (JS_IsException(v) && repl && agent->timed_out) {
    was_terminated(agent, ctx);
    send_error_code(s, id, -32603, "Internal error", NULL);
  } else {
    agent->answer_quietly = no_effect;
    send_evaluation(s, id, ctx, v, group, &opt);
  }
  JS_FreeContext(ctx);
}

static void runtime_await_promise(Session *s, int id, const Json *params) {
  Object *o = find_object(s, id, json_get_string(params, "promiseObjectId"));
  WrapOptions opt;
  if (!o || !read_wrap_options(s, id, params, &opt)) return;
  if (!JS_IsPromise(o->value)) {
    send_error(s, id, "Could not find promise with given id");
    return;
  }
  char *group = copy_string(o->group ? o->group : "");
  wait_for(s, id, o->ctx, JS_DupValue(o->ctx, o->value), group, &opt, false);
  free(group);
  run_jobs(s->agent);
}

static void runtime_call_function_on(Session *s, int id, const Json *params) {
  QJSCDPAgent *agent = s->agent;
  const char *text = json_get_string(params, "functionDeclaration");
  const char *object_id = json_get_string(params, "objectId");
  const char *group = json_get_string(params, "objectGroup");
  const Json *list = json_get(params, "arguments");
  WrapOptions opt;
  JSContext *ctx;
  JSValue recv, fn = JS_UNDEFINED, v = JS_UNDEFINED;
  char *own_group = NULL, *source = NULL;
  JSValue args[256];
  int argc = 0;
  const int named = (object_id != NULL) +
                    (json_get(params, "executionContextId") != NULL) +
                    (json_get(params, "uniqueContextId") != NULL);

  if (named > 1) {
    send_invalid(
        s, id,
        "ObjectId, executionContextId and uniqueContextId must mutually "
        "exclude each other");
    return;
  }
  if (named < 1) {
    send_invalid(
        s, id,
        "Either objectId or executionContextId or uniqueContextId must be "
        "specified");
    return;
  }
  if (object_id) {
    Object *o = find_object(s, id, object_id);
    if (!o || !read_wrap_options(s, id, params, &opt)) return;
    ctx = JS_DupContext(o->ctx);
    recv = JS_DupValue(ctx, o->value);
    if (!group && o->group) group = own_group = copy_string(o->group);
  } else {
    Context *c = wanted_context(s, id, params, "executionContextId");
    if (!c || !read_wrap_options(s, id, params, &opt)) return;
    ctx = JS_DupContext(c->ctx);
    recv = JS_GetGlobalObject(ctx);
  }
  const bool silent = json_is_true(params, "silent");
  const bool no_effect = json_is_true(params, "throwOnSideEffect");
  agent->muted += silent;
  agent->silent += silent;
  agent->quiet += no_effect;
  for (const Json *a = list ? list->first : NULL; a && argc < 256;
       a = a->next, argc++)
    if (!call_argument(s, id, ctx, a, &args[argc])) goto done;
  /* the text is that of V8, but for one that can end in a comment */
  const char *last = strrchr(text, '\n');
  source = text_format(strstr(last ? last : text, "//") ? "(%s\n)" : "(%s)", text);
  if (no_effect) begin_quiet(agent);
  fn = JS_Eval(ctx, source, strlen(source), "", JS_EVAL_TYPE_GLOBAL);
  if (JS_IsException(fn)) {
    if (no_effect) fn = end_quiet(agent, ctx, fn);
    opt.mode = WRAP_ID;
    send_evaluation(s, id, ctx, fn, group, &opt);
    fn = JS_UNDEFINED;
    goto done;
  }
  if (!JS_IsFunction(ctx, fn)) {
    if (no_effect) stop_quiet(agent, ctx);
    send_error(s, id, "Given expression does not evaluate to a function");
    goto done;
  }
  JS_SetDebugCodegen(agent->rt, true);
  v = JS_Call(ctx, fn, recv, argc, vc(args));
  JS_SetDebugCodegen(agent->rt, false);
  if (no_effect) v = end_quiet(agent, ctx, v);
  if (!no_effect && !JS_IsException(v)) run_jobs(agent);
  if (s->dead || !context_of(agent, ctx)) {
    if (JS_IsException(v)) drop_exception(ctx);
    JS_FreeValue(ctx, v);
    if (!s->dead) send_error(s, id, "Cannot find context with specified id");
  } else if (!JS_IsException(v) && json_is_true(params, "awaitPromise")) {
    if (no_effect) {
      if (JS_IsPromise(v) && JS_PromiseState(ctx, v) == JS_PROMISE_FULFILLED) {
        JSValue r = JS_PromiseResult(ctx, v);
        JS_FreeValue(ctx, v);
        v = r;
      } else {
        JS_FreeValue(ctx, v);
        throw_effect(agent, ctx);
        v = JS_EXCEPTION;
      }
      agent->answer_quietly = true;
      send_evaluation(s, id, ctx, v, group, &opt);
    } else {
      wait_for(s, id, ctx, v, group, &opt, false);
      run_jobs(agent);
    }
  } else {
    agent->answer_quietly = no_effect;
    send_evaluation(s, id, ctx, v, group, &opt);
  }
done:
  agent->quiet -= no_effect;
  agent->silent -= silent;
  agent->muted -= silent;
  free(source);
  free(own_group);
  for (int i = 0; i < argc; i++) JS_FreeValue(ctx, args[i]);
  JS_FreeValue(ctx, fn);
  JS_FreeValue(ctx, recv);
  JS_FreeContext(ctx);
}

typedef struct {
  Session *s;
  Json *list;
  const char *group;
  WrapMode mode;
} PropertyList;

static bool list_property(void *opaque, JSContext *ctx, Property *p) {
  PropertyList *l = opaque;
  if (is_ending(l->s->agent)) return false;
  Json *d = json_object();
  json_set(d, "name", p->name);
  p->name = NULL;
  if (!JS_IsUninitialized(p->value)) {
    json_set(d, "value", wrap(l->s, ctx, p->value, l->group, l->mode));
    if (!p->thrown) json_set_bool(d, "writable", p->writable);
  }
  if (!JS_IsUninitialized(p->getter))
    json_set(d, "get", wrap(l->s, ctx, p->getter, l->group, l->mode));
  if (!JS_IsUninitialized(p->setter))
    json_set(d, "set", wrap(l->s, ctx, p->setter, l->group, l->mode));
  json_set_bool(d, "configurable", p->configurable);
  json_set_bool(d, "enumerable", p->enumerable);
  if (p->thrown) json_set_bool(d, "wasThrown", true);
  json_set_bool(d, "isOwn", p->own);
  if (!JS_IsUninitialized(p->symbol))
    json_set(d, "symbol", wrap(l->s, ctx, p->symbol, l->group, l->mode));
  json_push(l->list, d);
  return true;
}

static void runtime_get_properties(Session *s, int id, const Json *params) {
  QJSCDPAgent *agent = s->agent;
  Object *o = find_object(s, id, json_get_string(params, "objectId"));
  if (!o) return;
  if (!JS_IsObject(o->value)) {
    send_error(s, id, "Value with given id is not an object");
    return;
  }
  JSContext *ctx = JS_DupContext(o->ctx);
  JSValue v = JS_DupValue(ctx, o->value);
  char *group = copy_string(o->group ? o->group : "");
  const bool accessors = json_is_true(params, "accessorPropertiesOnly");
  Json *r = json_object();
  PropertyList l = {
      s, json_array(), group,
      json_is_true(params, "generatePreview") ? WRAP_PREVIEW : WRAP_ID};

  agent->muted++;
  agent->silent++;
  if (!walk_properties(
          agent, ctx, v, json_is_true(params, "ownProperties"), accessors,
          json_is_true(params, "nonIndexedPropertiesOnly"), list_property,
          &l)) {
    JSValue exc = JS_GetException(ctx);
    json_free(l.list);
    json_set(r, "result", json_array());
    json_set(
        r, "exceptionDetails",
        exception_details(s, ctx, exc, group, "Uncaught", false, true));
    JS_FreeValue(ctx, exc);
  } else {
    json_set(r, "result", l.list);
    for (int part = accessors ? 1 : 0; part < 2; part++) {
      JSValue list = part ? JS_GetDebugPrivates(ctx, v)
                          : internal_properties(agent, ctx, v);
      Json *out = json_array();
      int64_t n = 0;
      if (JS_IsArray(list)) JS_GetLength(ctx, list, &n);
      if (JS_IsException(list)) drop_exception(ctx);
      for (int64_t i = 0; i < n && !is_ending(agent); i += part ? 4 : 2) {
        const int kind = part ? int_property(ctx, list, i + 1) : 0;
        if (kind == 1 || (part && accessors && kind != 2)) continue;
        JSValue e = JS_GetPropertyInt64(ctx, list, i + (part ? 2 : 1));
        Json *d = json_object();
        json_set(
            d, "name", text_of_free(ctx, JS_GetPropertyInt64(ctx, list, i)));
        if (kind != 2) {
          json_set(d, "value", wrap(s, ctx, e, group, WRAP_ID));
        } else {
          JSValue set = JS_GetPropertyInt64(ctx, list, i + 3);
          if (!JS_IsUndefined(e))
            json_set(d, "get", wrap(s, ctx, e, group, WRAP_ID));
          if (!JS_IsUndefined(set))
            json_set(d, "set", wrap(s, ctx, set, group, WRAP_ID));
          JS_FreeValue(ctx, set);
        }
        json_push(out, d);
        JS_FreeValue(ctx, e);
      }
      JS_FreeValue(ctx, list);
      if (out && out->first)
        json_set(r, part ? "privateProperties" : "internalProperties", out);
      else
        json_free(out);
    }
  }
  agent->muted--;
  agent->silent--;
  if (was_terminated(agent, ctx)) {
    json_free(r);
    send_error(s, id, ENDED);
  } else {
    send_result(s, id, r);
  }
  free(group);
  JS_FreeValue(ctx, v);
  JS_FreeContext(ctx);
}

static void runtime_release_object(Session *s, int id, const Json *params) {
  Object *o = find_object(
      s, s->shared ? -1 : id, json_get_string(params, "objectId"));
  if (!o && !s->shared) return;
  if (o) forget_object(s, (int)(o - s->objs));
  send_result(s, id, NULL);
}

static void runtime_release_group(Session *s, int id, const Json *params) {
  const char *group = json_get_string(params, "objectGroup");
  release_group(s, group ? group : "");
  send_result(s, id, NULL);
}

static void runtime_run_if_waiting(Session *s, int id, const Json *params) {
  (void)params;
  let_go(s);
  send_result(s, id, NULL);
}

static void runtime_custom_formatters(Session *s, int id, const Json *params) {
  if (!s->runtime_enabled) {
    send_error(s, id, "Runtime agent is not enabled");
    return;
  }
  s->custom_formatters = json_is_true(params, "enabled");
  send_result(s, id, NULL);
}

static void runtime_max_stack(Session *s, int id, const Json *params) {
  const int size = json_get_int(params, "size", 0);
  if (size < 0) {
    send_error(s, id, "maxCallStackSizeToCapture should be non-negative");
    return;
  }
  if (!s->runtime_enabled) {
    send_error(s, id, "Runtime agent is not enabled");
    return;
  }
  s->stack_size = size;
  send_result(s, id, NULL);
}

static void runtime_discard(Session *s, int id, const Json *params) {
  (void)params;
  clear_messages(s->agent, s->group);
  send_result(s, id, NULL);
}

static void runtime_compile_script(Session *s, int id, const Json *params) {
  QJSCDPAgent *agent = s->agent;
  const char *text = json_get_string(params, "expression");
  const char *url = json_get_string(params, "sourceURL");
  const bool keep = json_is_true(params, "persistScript");
  if (!s->runtime_enabled) {
    send_error(s, id, "Runtime agent is not enabled");
    return;
  }
  Context *c = wanted_context(s, id, params, "executionContextId");
  if (!c) return;
  JSContext *ctx = c->ctx;
  Json *r = json_object();
  agent->failed_script = 0;
  agent->hidden_scripts += !keep;
  JSValue v = JS_Eval(
      ctx, text, strlen(text), url ? url : "",
      JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
  agent->hidden_scripts -= !keep;
  if (JS_IsException(v)) {
    JSValue exc = JS_GetException(ctx);
    json_set(
        r, "exceptionDetails",
        exception_details(s, ctx, exc, "", "Uncaught", false, true));
    JS_FreeValue(ctx, exc);
  } else if (keep && grow(&s->compiled, s->ncompiled, sizeof(Compiled))) {
    Compiled *k = &s->compiled[s->ncompiled++];
    k->id = (int)agent->last_script;
    k->func = JS_DupValue(ctx, v);
    k->ctx = JS_DupContext(ctx);
    json_set_id(r, "scriptId", k->id);
  }
  agent->failed_script = 0;
  JS_FreeValue(ctx, v);
  send_result(s, id, r);
}

static void runtime_run_script(Session *s, int id, const Json *params) {
  QJSCDPAgent *agent = s->agent;
  const char *script = json_get_string(params, "scriptId");
  const char *group = json_get_string(params, "objectGroup");
  WrapOptions opt;
  int i;
  if (!s->runtime_enabled) {
    send_error(s, id, "Runtime agent is not enabled");
    return;
  }
  for (i = 0; i < s->ncompiled; i++)
    if (script && s->compiled[i].id == atoi(script)) break;
  if (i == s->ncompiled) {
    send_error(s, id, "No script with given id");
    return;
  }
  Context *c = wanted_context(s, id, params, "executionContextId");
  if (!c || !read_wrap_options(s, id, params, &opt)) return;
  Compiled k = s->compiled[i];
  s->compiled[i] = s->compiled[--s->ncompiled];
  JSContext *ctx = JS_DupContext(c->ctx);
  const bool silent = json_is_true(params, "silent");
  JSValue commands = JS_UNDEFINED;
  if (json_is_true(params, "includeCommandLineAPI") && s->trusted)
    commands = install_commands(s, ctx, false);
  agent->muted += silent;
  agent->silent += silent;
  JSValue v = JS_EvalFunction(ctx, k.func);
  agent->silent -= silent;
  agent->muted -= silent;
  JS_FreeContext(k.ctx);
  if (!JS_IsException(v)) run_jobs(agent);
  remove_commands(ctx, commands);
  if (!JS_IsException(v) && json_is_true(params, "awaitPromise")) {
    wait_for(s, id, ctx, v, group, &opt, false);
    run_jobs(agent);
  } else {
    send_evaluation(s, id, ctx, v, group, &opt);
  }
  JS_FreeContext(ctx);
}

static void runtime_query_objects(Session *s, int id, const Json *params) {
  Object *o = find_object(s, id, json_get_string(params, "prototypeObjectId"));
  const char *group = json_get_string(params, "objectGroup");
  if (!o) return;
  if (!JS_IsObject(o->value)) {
    send_error(s, id, "Prototype should be instance of Object");
    return;
  }
  JSContext *ctx = o->ctx;
  char *own = copy_string(o->group ? o->group : "");
  JSValue all = JS_QueryObjects(ctx, o->value);
  JSValue list = JS_IsException(all) ? JS_DupValue(ctx, all) : JS_NewArray(ctx);
  int64_t n = 0;
  uint32_t k = 0;
  if (!JS_IsException(all)) JS_GetLength(ctx, all, &n);
  for (int64_t i = 0; i < n; i++) {
    JSValue e = JS_GetPropertyInt64(ctx, all, i);
    const bool shown =
        !s->agent->client.inspectable ||
        s->agent->client.inspectable(s->agent->client.opaque, ctx, e);
    if (shown)
      JS_DefinePropertyValueUint32(ctx, list, k++, e, JS_PROP_C_W_E);
    else
      JS_FreeValue(ctx, e);
  }
  if (JS_IsException(list)) {
    drop_exception(ctx);
    send_error_code(s, id, -32603, "Internal error", NULL);
  } else {
    Json *r = json_object();
    json_set(r, "objects", wrap(s, ctx, list, group ? group : own, WRAP_ID));
    send_result(s, id, r);
  }
  free(own);
  JS_FreeValue(ctx, all);
  JS_FreeValue(ctx, list);
}

static void runtime_lexical_names(Session *s, int id, const Json *params) {
  Context *c = wanted_context(s, id, params, "executionContextId");
  if (!c) return;
  JSValue names = JS_GetGlobalLexicalNames(c->ctx);
  Json *r = json_object(), *list = json_array();
  int64_t n = 0;
  if (JS_IsException(names)) drop_exception(c->ctx);
  if (JS_IsArray(names)) JS_GetLength(c->ctx, names, &n);
  for (int64_t i = 0; i < n; i++)
    json_push(
        list, text_of_free(c->ctx, JS_GetPropertyInt64(c->ctx, names, i)));
  JS_FreeValue(c->ctx, names);
  json_set(r, "names", list);
  send_result(s, id, r);
}

static void runtime_isolate_id(Session *s, int id, const Json *params) {
  (void)params;
  if (!s->trusted) {
    send_error(
        s, id, "Runtime.getIsolateId is not allowed for untrusted clients");
    return;
  }
  char text[24];
  snprintf(text, sizeof(text), "%llx", (unsigned long long)s->agent->isolate_id);
  Json *r = json_object();
  json_set_string(r, "id", text);
  send_result(s, id, r);
}

static void runtime_heap_usage(Session *s, int id, const Json *params) {
  (void)params;
  if (!s->trusted) {
    send_error(
        s, id, "Runtime.getHeapUsage is not allowed for untrusted clients");
    return;
  }
  JSMemoryUsage u;
  JS_ComputeMemoryUsage(s->agent->rt, &u);
  Json *r = json_object();
  json_set_int(r, "usedSize", u.memory_used_size);
  json_set_int(r, "totalSize", u.malloc_size);
  json_set_int(r, "embedderHeapUsedSize", 0);
  json_set_int(r, "backingStorageSize", 0);
  send_result(s, id, r);
}

static void runtime_terminate(Session *s, int id, const Json *params) {
  QJSCDPAgent *agent = s->agent;
  (void)params;
  if (!s->trusted) {
    send_error(
        s, id,
        "Runtime.terminateExecution is not allowed for untrusted clients");
    return;
  }
  /* if nothing runs, the next script ends before it begins */
  agent->terminating = true;
  JS_RequestDebugInterrupt(agent->rt);
  send_result(s, id, NULL);
}

/* data: [name] */
static JSValue binding_called(
    JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv,
    int magic, JSValueConst *data) {
  QJSCDPAgent *agent = agent_of(ctx);
  Context *c = agent ? context_of(agent, ctx) : NULL;
  (void)this_val, (void)magic;
  if (argc != 1 || !JS_IsString(argv[0]))
    return JS_ThrowErrorMessage(
        ctx, "Invalid arguments: should be exactly one string.");
  if (!c) return JS_UNDEFINED;
  Json *name = text_of(ctx, data[0]), *payload = text_of(ctx, argv[0]);
  enter(agent);
  EACH_SESSION(s, agent, c->group) {
    bool active = false;
    for (const Json *b = s->active ? s->active->first : NULL; b; b = b->next)
      active |= strcmp(b->text, json_text_of(name)) == 0;
    if (!active) continue;
    Json *p = json_object();
    json_set(p, "name", json_copy(name));
    json_set(p, "payload", json_copy(payload));
    json_set_int(p, "executionContextId", c->id);
    send_event(s, "Runtime.bindingCalled", p);
  }
  leave(agent);
  json_free(name);
  json_free(payload);
  return JS_UNDEFINED;
}

static void add_binding(Session *s, Context *c, const char *name) {
  JSContext *ctx = c->ctx;
  bool active = false, here = false;
  char *key = text_format("%d %s", c->id, name);
  for (const Json *b = s->active ? s->active->first : NULL; b; b = b->next)
    active |= strcmp(b->text, name) == 0;
  for (const Json *b = s->placed ? s->placed->first : NULL; b; b = b->next)
    here |= strcmp(b->text, key) == 0;
  if (!s->active) s->active = json_array();
  if (!s->placed) s->placed = json_array();
  if (!active) json_push(s->active, json_string(name));
  if (!active || !here) {
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue data = JS_NewString(ctx, name);
    JSValue f = JS_NewCFunctionData(ctx, binding_called, 0, 0, 1, vc(&data));
    JS_DefinePropertyValueStr(
        ctx, f, "name", JS_NewString(ctx, name), JS_PROP_CONFIGURABLE);
    if (JS_SetPropertyStr(ctx, global, name, f) < 0) drop_exception(ctx);
    JS_FreeValue(ctx, data);
    JS_FreeValue(ctx, global);
    json_push(s->placed, json_string(key));
  }
  free(key);
}

static void runtime_add_binding(Session *s, int id, const Json *params) {
  QJSCDPAgent *agent = s->agent;
  const char *name = json_get_string(params, "name");
  const char *of = json_get_string(params, "executionContextName");
  const bool one = json_get(params, "executionContextId") != NULL;
  if (one && of) {
    send_invalid(
        s, id,
        "executionContextName is mutually exclusive with executionContextId");
    return;
  }
  if (one) {
    Context *c = context_by_id(s, json_get_int(params, "executionContextId", 0));
    if (!c) {
      send_invalid(
          s, id, "Cannot find execution context with given executionContextId");
      return;
    }
    add_binding(s, c, name);
  } else {
    Json *b = json_object();
    json_set_string(b, "name", name);
    if (of) json_set_string(b, "context", of);
    if (!s->bindings) s->bindings = json_array();
    json_push(s->bindings, b);
    for (int i = 0; i < agent->ncontexts; i++) {
      Context *c = agent->contexts[i];
      if ((s->shared || c->group == s->group) &&
          (!of || strcmp(of, c->name) == 0))
        add_binding(s, c, name);
    }
  }
  send_result(s, id, NULL);
}

static void runtime_remove_binding(Session *s, int id, const Json *params) {
  const char *name = json_get_string(params, "name");
  Json *kept = json_array();
  for (const Json *b = s->bindings ? s->bindings->first : NULL; b; b = b->next)
    if (strcmp(json_text_of(json_get(b, "name")), name) != 0)
      json_push(kept, json_copy(b));
  json_free(s->bindings);
  s->bindings = kept;
  kept = json_array();
  for (const Json *b = s->active ? s->active->first : NULL; b; b = b->next)
    if (strcmp(b->text, name) != 0) json_push(kept, json_copy(b));
  json_free(s->active);
  s->active = kept;
  send_result(s, id, NULL);
}

static void add_bindings_to(Session *s, Context *c) {
  if (!s->runtime_enabled) return;
  /* the program can have a setter of that name, which may end the context */
  for (const Json *b = s->bindings ? s->bindings->first : NULL; b;
       b = b->next) {
    const char *of = json_get_string(b, "context");
    if (context_of(s->agent, c->ctx) != c) return;
    if (!of || strcmp(of, c->name) == 0)
      add_binding(s, c, json_text_of(json_get(b, "name")));
  }
}

static void runtime_exception_details(Session *s, int id, const Json *params) {
  Object *o = find_object(s, id, json_get_string(params, "errorObjectId"));
  if (!o) return;
  if (!JS_IsError(o->value)) {
    send_error(s, id, "errorObjectId is not a JS error object");
    return;
  }
  QJSCDPAgent *agent = s->agent;
  JSContext *ctx = JS_DupContext(o->ctx);
  JSValue v = JS_DupValue(ctx, o->value);
  char *group = copy_string(o->group ? o->group : "");
  Json *text = error_text(agent, ctx, v), *r = json_object();
  char *stop = text ? strstr(text->text, "\n    at ") : NULL;
  if (stop) *stop = 0;
  /* where the error was made, not where it was thrown last */
  forget_throw(agent);
  Json *d = exception_details(s, ctx, v, group, text ? text->text : "", text && strncmp(text->text, "Uncaught (in promise)", 21) == 0, true);
  if (!json_get(d, "stackTrace")) {
    json_put(d, "lineNumber", json_text(J_RAW, "-1", 2));
    json_put(d, "columnNumber", json_text(J_RAW, "-1", 2));
  }
  json_set(r, "exceptionDetails", d);
  send_result(s, id, r);
  json_free(text);
  free(group);
  JS_FreeValue(ctx, v);
  JS_FreeContext(ctx);
}

static void console_enable(Session *s, int id, const Json *params) {
  QJSCDPAgent *agent = s->agent;
  (void)params;
  if (!s->console_enabled) {
    s->console_enabled = true;
    for (int i = 0; i < agent->nmessages && !s->dead; i++)
      if (agent->messages[i]->group == s->group)
        report_to_console(s, agent->messages[i]);
  }
  send_result(s, id, NULL);
}

static void console_disable(Session *s, int id, const Json *params) {
  (void)params;
  s->console_enabled = false;
  send_result(s, id, NULL);
}

static void answer_empty(Session *s, int id, const Json *params) {
  (void)params;
  send_result(s, id, NULL);
}
