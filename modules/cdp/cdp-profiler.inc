/* The domains Profiler, HeapProfiler and Schema. Part of quickjs-cdp.c. */

/* ---- CPU profiles ---- */

static void free_profile(Profile *p) {
  json_free(p->title);
  json_free(p->id);
}

static JSContext *any_context(const Session *s) {
  for (int i = 0; i < s->agent->ncontexts; i++)
    if (s->shared || s->agent->contexts[i]->group == s->group)
      return s->agent->contexts[i]->ctx;
  /* a profile can be asked for when the program is over */
  return s->agent->ncontexts ? s->agent->contexts[0]->ctx : JS_GetFirstContext(s->agent->rt);
}

/* The number of the engine's recording, 0 for none. */
static uint32_t start_recording(Session *s) {
  JSContext *ctx = any_context(s);
  return ctx ? JS_StartCPUProfile(ctx, (uint32_t)s->sampling_interval) : 0;
}

/* The engine does not know what scripts are called here: it gives the name they came with, and none for modules of WebAssembly. */
static char *with_urls(const Session *s, const char *text, size_t *len) {
  static const char mark[] = "\"scriptId\":\"", mark2[] = "\",\"url\":\"";
  DynBuf b;
  dbuf_init(&b);
  /* no name looks like the mark, as its quotes have a backslash */
  for (const char *p = text, *at;; p = at) {
    at = strstr(p, mark);
    if (!at) {
      dbuf_put(&b, p, strlen(p) + 1);
      break;
    }
    char *end;
    const uint32_t id = (uint32_t)strtoul(at + sizeof(mark) - 1, &end, 10);
    const Script *k = id && strncmp(end, mark2, sizeof(mark2) - 1) == 0 ? script_by_id(s->agent, id) : NULL;
    at = end;
    if (k && !k->internal && k->url) at += sizeof(mark2) - 2;
    dbuf_put(&b, p, (size_t)(at - p));
    if (at != end) {
      json_write_string(&b, k->url, strlen(k->url));
      for (at++; *at && *at != '"'; at++)
        if (*at == '\\' && at[1]) at++;
      if (*at) at++;
    }
  }
  if (dbuf_error(&b)) {
    dbuf_free(&b);
    return NULL;
  }
  *len = b.size - 1;
  return (char *)b.buf;
}

/* Ends it. The text is JSON of the type Profile already. */
static Json *stop_recording(Session *s, uint32_t recording) {
  size_t len = 0;
  JSContext *ctx = any_context(s);
  char *text = ctx && recording ? JS_StopCPUProfile(ctx, recording, &len) : NULL;
  char *named = text ? with_urls(s, text, &len) : NULL;
  Json *j = named ? json_text(J_RAW, named, len) : NULL;
  free(named);
  JS_FreeInspectText(text);
  return j;
}

static Json *next_profile_id(void) {
  static _Atomic int last;
  char text[16];
  snprintf(text, sizeof(text), "%d", ++last);
  return json_string(text);
}

static void profiler_enable(Session *s, int id, const Json *params) {
  (void)params;
  s->profiler_enabled = true;
  send_result(s, id, NULL);
}

static void stop_profiler(Session *s) {
  for (int i = 0; i < s->nprofiles; i++) {
    json_free(stop_recording(s, s->profiles[i].recording));
    free_profile(&s->profiles[i]);
  }
  s->nprofiles = 0;
  if (s->own_recording) json_free(stop_recording(s, s->own_recording));
  s->own_recording = 0;
  s->profiler_enabled = false;
}

static void profiler_disable(Session *s, int id, const Json *params) {
  (void)params;
  stop_profiler(s);
  send_result(s, id, NULL);
}

static void profiler_interval(Session *s, int id, const Json *params) {
  const int us = json_get_int(params, "interval", 0);
  if (s->own_recording || s->nprofiles) {
    send_error(s, id, "Cannot change sampling interval when profiling.");
  } else if (us <= 0) {
    send_error(s, id, "Invalid sampling interval");
  } else {
    s->sampling_interval = us;
    send_result(s, id, NULL);
  }
}

static void profiler_start(Session *s, int id, const Json *params) {
  (void)params;
  if (!s->profiler_enabled) {
    send_error(s, id, "Profiler is not enabled");
    return;
  }
  if (!s->own_recording) s->own_recording = start_recording(s);
  if (!s->own_recording)
    send_error_code(s, id, -32603, "Internal error", NULL);
  else
    send_result(s, id, NULL);
}

static void profiler_stop(Session *s, int id, const Json *params) {
  (void)params;
  if (!s->own_recording) {
    send_error(s, id, "No recording profiles found");
    return;
  }
  Json *profile = stop_recording(s, s->own_recording);
  s->own_recording = 0;
  if (!profile) {
    send_error(s, id, "Profile is not found");
    return;
  }
  Json *r = json_object();
  json_set(r, "profile", profile);
  send_result(s, id, r);
}

/* console.profile() and console.profileEnd() */
static void console_profile(
    QJSCDPAgent *agent, JSContext *ctx, bool start, const char *title) {
  const Context *c = context_of(agent, ctx);
  JSDebugFrameInfo f;
  int level = 0;
  bool placed;
  if (!c) return;
  while ((placed = JS_GetFrameInfoAtLevel(ctx, level, &f) == 0) && f.is_native) level++;
  EACH_SESSION(s, agent, c->group) {
    if (!s->profiler_enabled) continue;
    int at = -1;
    /* a title can be used more than once, and the empty one ends what started last */
    for (int i = 0; !start && i < s->nprofiles && (at < 0 || !*title); i++)
      if (!*title || strcmp(json_text_of(s->profiles[i].title), title) == 0) at = i;
    if (!start && at < 0) continue;
    Json *p = json_object(), *profile = NULL, *name = NULL;
    if (start) {
      if (!grow(&s->profiles, s->nprofiles, sizeof(Profile))) {
        json_free(p);
        continue;
      }
      Profile *n = &s->profiles[s->nprofiles++];
      n->id = next_profile_id();
      n->title = json_string(title);
      n->recording = start_recording(s);
      json_set(p, "id", json_copy(n->id));
      name = json_copy(n->title);
    } else {
      Profile old = s->profiles[at];
      memmove(s->profiles + at, s->profiles + at + 1,
              sizeof(Profile) * (size_t)(--s->nprofiles - at));
      profile = stop_recording(s, old.recording);
      if (!profile) {
        free_profile(&old);
        json_free(p);
        continue;
      }
      json_set(p, "id", old.id);
      name = old.title;
    }
    json_set(p, "location", placed ? location((int)f.script_id, f.line + 1, f.col + 1) : location(0, 1, 1)); /* V8 counts from 1 here */
    json_set(p, "profile", profile);
    json_set(p, "title", name);
    send_event(s, start ? "Profiler.consoleProfileStarted" : "Profiler.consoleProfileFinished", p);
  }
}

/* ---- coverage ---- */

/* What the engine counts, as the protocol's ScriptCoverage. `reset`: counts
   start again. */
static Json *coverage(Session *s, bool detailed, bool counts, bool reset) {
  QJSCDPAgent *agent = s->agent;
  Json *list = json_array();
  JSContext *ctx = any_context(s);
  JSDebugCoverage *all = NULL;
  const int flags = (reset ? JS_DEBUG_COVERAGE_RESET : 0) |
                    (counts ? 0 : JS_DEBUG_COVERAGE_BINARY) |
                    (detailed ? JS_DEBUG_COVERAGE_PARTS : 0);
  const int n = ctx ? JS_GetDebugCoverage(ctx, &all, flags) : 0;

  for (int i = 0; i < n;) {
    int to = i;
    while (to < n && all[to].script == all[i].script) to++;
    const Script *k = script_by_id(agent, all[i].script);
    if (!k || k->internal || k->failed || (!s->shared && k->group != s->group)) {
      i = to;
      continue;
    }
    Json *e = json_object(), *functions = json_array();
    json_set_id(e, "scriptId", (int)k->id);
    json_set_string(e, "url", k->url);
    for (; i < to; i++) {
      const JSDebugCoverage *c = &all[i];
      Json *f = json_object(), *ranges = json_array();
      const char *name = c->name != JS_ATOM_NULL ? JS_AtomToCString(ctx, c->name) : NULL;
      json_set_string(f, "functionName", name && (*name != '<' || strstr(name, "_initializer>")) ? name : "");
      JS_FreeCString(ctx, name);
      const bool blocks = detailed && c->nranges > 0;
      for (int j = 0; j < (blocks ? c->nranges : 1); j++) {
        const uint32_t count = blocks ? c->ranges[j].count : c->count;
        Json *r = json_object();
        json_set_int(r, "startOffset", blocks ? c->ranges[j].start : c->start);
        json_set_int(r, "endOffset", blocks ? c->ranges[j].end : c->end);
        json_set_int(r, "count", count);
        json_push(ranges, r);
      }
      json_set(f, "ranges", ranges);
      json_set_bool(f, "isBlockCoverage", blocks);
      json_push(functions, f);
    }
    json_set(e, "functions", functions);
    json_push(list, e);
  }
  if (ctx) JS_FreeDebugCoverage(ctx, all, n);
  return list;
}

static void set_seconds(Json *r) {
  json_set_double(r, "timestamp", now_ms_real() / 1000);
}

static void profiler_start_coverage(Session *s, int id, const Json *params) {
  JSContext *ctx = any_context(s);
  if (!s->profiler_enabled) {
    send_error(s, id, "Profiler is not enabled");
    return;
  }
  s->coverage = true;
  s->coverage_counts = json_get_bool(params, "callCount", false);
  s->coverage_blocks = json_get_bool(params, "detailed", false);
  qjs_cdp_make_stops(s->agent);
  if (ctx) JS_SetDebugCoverage(ctx, s->coverage_blocks ? 2 : 1);
  update_tracing(s->agent);
  need_all_stops(s->agent, s->group);
  Json *r = json_object();
  set_seconds(r);
  send_result(s, id, r);
}

static void stop_coverage(Session *s) {
  JSContext *ctx = any_context(s);
  int mode = 0;
  s->coverage = false;
  for (const Session *e = s->agent->sessions; e; e = e->next)
    if (!e->dead && e->coverage && mode < 1 + e->coverage_blocks) mode = 1 + e->coverage_blocks;
  if (ctx) JS_SetDebugCoverage(ctx, mode);
  update_tracing(s->agent);
}

static void profiler_stop_coverage(Session *s, int id, const Json *params) {
  (void)params;
  if (!s->profiler_enabled) {
    send_error(s, id, "Profiler is not enabled");
    return;
  }
  stop_coverage(s);
  send_result(s, id, NULL);
}

static void profiler_take_coverage(Session *s, int id, const Json *params) {
  (void)params;
  if (!s->coverage) {
    send_error(s, id, "Precise coverage has not been started.");
    return;
  }
  Json *r = json_object();
  json_set(r, "result", coverage(s, s->coverage_blocks, s->coverage_counts, true));
  set_seconds(r);
  send_result(s, id, r);
}

static void profiler_best_effort(Session *s, int id, const Json *params) {
  (void)params;
  Json *r = json_object();
  json_set(r, "result", coverage(s, false, false, false));
  send_result(s, id, r);
}

/* ---- the heap ---- */

enum { HEAP_CHUNK = 1 << 20 };

typedef struct {
  Session *s;
  DynBuf b;
  bool progress; /* is to be told that the snapshot is ready */
} HeapWriter;

static void report_progress(Session *s, int done, int total, bool finished) {
  Json *p = json_object();
  json_set_int(p, "done", done);
  json_set_int(p, "total", total);
  if (finished) json_set_bool(p, "finished", true);
  send_event(s, "HeapProfiler.reportHeapSnapshotProgress", p);
}

static bool send_chunk(HeapWriter *w) {
  /* a frontend begins to read when it hears of the end, and forgets the pieces before that */
  if (w->progress) report_progress(w->s, 100, 100, true);
  w->progress = false;
  Json *p = json_object();
  json_set(p, "chunk", json_text(J_STRING, w->b.buf ? (char *)w->b.buf : "", w->b.size));
  w->b.size = 0;
  send_event(w->s, "HeapProfiler.addHeapSnapshotChunk", p);
  return !w->s->dead && !w->s->agent->dead;
}

/* The pieces are ended where a character does. */
static bool write_chunk(void *opaque, const char *text, size_t len) {
  HeapWriter *w = opaque;
  while (len) {
    size_t n = HEAP_CHUNK - w->b.size;
    if (n > len) n = len;
    while (n > 1 && n < len && ((uint8_t)text[n] & 0xC0) == 0x80) n--;
    if (dbuf_put(&w->b, text, n)) return false;
    text += n;
    len -= n;
    if (w->b.size + 4 > HEAP_CHUNK && !send_chunk(w)) return false;
  }
  return true;
}

/* What the frontends hold is not kept by the program. */
static void heap_holds(void *opaque, JSHeapSnapshotSink *sink) {
  const QJSCDPAgent *agent = opaque;
  for (const Session *s = agent->sessions; s; s = s->next)
    for (int i = 0; i < s->nobjs; i++) {
      JS_HeapSnapshotHold(sink, s->objs[i].value, "DevTools console");
    }
  for (int i = 0; i < agent->nmessages; i++) {
    const Message *m = agent->messages[i];
    for (int k = 0; k < m->nargs; k++)
      JS_HeapSnapshotHold(sink, m->args[k], "DevTools console");
  }
}

static const char *heap_context_name(void *opaque, JSContext *ctx) {
  const Context *c = context_of(opaque, ctx);
  return c && c->origin && *c->origin ? c->origin : NULL;
}

static bool send_snapshot(Session *s, const Json *params) {
  QJSCDPAgent *agent = s->agent;
  HeapWriter w = {s, {0}, false};
  JSHeapSnapshotOptions opt = {0};
  const bool progress = json_is_true(params, "reportProgress");
  opt.opaque = agent;
  opt.numbers = json_is_true(params, "captureNumericValue");
  opt.context_name = heap_context_name;
  opt.holds = heap_holds;
  dbuf_init(&w.b);
  if (progress) report_progress(s, 0, 100, false);
  w.progress = progress;
  const bool ok = JS_WriteHeapSnapshot(agent->rt, &opt, write_chunk, &w) == 0;
  if (ok && w.b.size && !s->dead) send_chunk(&w);
  dbuf_free(&w.b);
  return ok;
}

static void heap_snapshot(Session *s, int id, const Json *params) {
  if (send_snapshot(s, params)) send_result(s, id, NULL);
  else send_error(s, id, "Failed to take heap snapshot");
}

static void heap_enable(Session *s, int id, const Json *params) {
  (void)params;
  s->heap_enabled = true;
  send_result(s, id, NULL);
}

static void stop_heap_profiler(Session *s) {
  JSContext *ctx = any_context(s);
  if (s->allocations && ctx) JS_StopAllocationProfile(ctx);
  s->allocations = s->tracking = s->heap_enabled = false;
}

static void heap_disable(Session *s, int id, const Json *params) {
  (void)params;
  stop_heap_profiler(s);
  send_result(s, id, NULL);
}

static void heap_collect(Session *s, int id, const Json *params) {
  (void)params;
  JS_RunGC(s->agent->rt);
  JS_RunGC(s->agent->rt);
  forget_scripts(s->agent);
  send_result(s, id, NULL);
}

static void heap_object_by_id(Session *s, int id, const Json *params) {
  const char *name = json_get_string(params, "objectId");
  char *end = NULL;
  const unsigned long long n = name ? strtoull(name, &end, 10) : 0;
  JSContext *ctx = any_context(s);
  if (!name || !*name || *end) {
    send_error(s, id, "Invalid heap snapshot object id");
    return;
  }
  JSValue v = ctx ? JS_GetHeapObjectById(ctx, n) : JS_UNDEFINED;
  if (!JS_IsObject(v)) {
    if (ctx) JS_FreeValue(ctx, v);
    send_error(s, id, "Object is not available");
    return;
  }
  Json *r = json_object();
  s->agent->quiet++;
  json_set(r, "result", wrap(s, ctx, v, json_get_string(params, "objectGroup"), WRAP_ID));
  s->agent->quiet--;
  JS_FreeValue(ctx, v);
  send_result(s, id, r);
}

static void heap_id_of_object(Session *s, int id, const Json *params) {
  const Object *o = find_object(s, id, json_get_string(params, "objectId"));
  if (!o) return;
  const uint64_t n = JS_IsUndefined(o->value) ? 0 : JS_GetHeapObjectId(o->value);
  if (!n) {
    send_error_code(s, id, -32603, "Internal error", NULL);
    return;
  }
  char text[24];
  snprintf(text, sizeof(text), "%llu", (unsigned long long)n);
  Json *r = json_object();
  json_set_string(r, "heapSnapshotObjectId", text);
  send_result(s, id, r);
}

static void heap_inspected(Session *s, int id, const Json *params) {
  JSContext *ctx = any_context(s);
  const char *name = json_get_string(params, "heapObjectId");
  char *end = NULL;
  const unsigned long long n = name ? strtoull(name, &end, 10) : 0;
  if (!name || !*name || *end) {
    send_error(s, id, "Invalid heap snapshot object id");
    return;
  }
  JSValue v = ctx ? JS_GetHeapObjectById(ctx, n) : JS_UNDEFINED;
  if (JS_IsObject(v)) add_inspected(s, ctx, v);
  if (ctx) JS_FreeValue(ctx, v);
  send_result(s, id, NULL);
}

static void heap_start_sampling(Session *s, int id, const Json *params) {
  JSContext *ctx = any_context(s);
  const double interval = json_get_double(params, "samplingInterval", 32768);
  const double depth = json_get_double(params, "stackDepth", 128);
  if (interval < 1) {
    send_error(s, id, "Invalid sampling interval");
  } else if (depth < 1) {
    send_error(s, id, "Invalid stack depth");
  } else {
    s->allocations = ctx && JS_StartAllocationProfile(
        ctx, (size_t)interval, (int)depth,
        (json_is_true(params, "includeObjectsCollectedByMinorGC") ? JS_ALLOC_PROFILE_FREED : 0) |
            (json_is_true(params, "includeObjectsCollectedByMajorGC") ? JS_ALLOC_PROFILE_COLLECTED : 0));
    if (s->allocations) send_result(s, id, NULL);
    else send_error_code(s, id, -32603, "Internal error", NULL);
  }
}

static bool send_allocations(Session *s, int id, bool stop) {
  JSContext *ctx = any_context(s);
  size_t len = 0;
  char *text = ctx ? JS_GetAllocationProfile(ctx, &len) : NULL;
  if (!text) {
    send_error(s, id, "V8 sampling heap profiler was not started.");
    return false;
  }
  Json *r = json_object();
  json_set(r, "profile", json_text(J_RAW, text, len));
  JS_FreeInspectText(text);
  if (stop) {
    JS_StopAllocationProfile(ctx);
    s->allocations = false;
  }
  send_result(s, id, r);
  return true;
}

static void heap_get_sampling(Session *s, int id, const Json *params) {
  (void)params;
  send_allocations(s, id, false);
}

static void heap_stop_sampling(Session *s, int id, const Json *params) {
  (void)params;
  send_allocations(s, id, true);
}

/* The timeline: how much there is, now and then. */
static void send_heap_stats(Session *s) {
  JSMemoryUsage u;
  JS_ComputeMemoryUsage(s->agent->rt, &u);
  Json *p = json_object(), *list = json_array();
  char num[32];
  const long long triple[3] = {0, (long long)u.obj_count, (long long)u.memory_used_size};
  for (int i = 0; i < 3; i++) {
    snprintf(num, sizeof(num), "%lld", triple[i]);
    json_push(list, json_text(J_RAW, num, strlen(num)));
  }
  json_set(p, "statsUpdate", list);
  send_event(s, "HeapProfiler.heapStatsUpdate", p);
  p = json_object();
  json_set_int(p, "lastSeenObjectId", u.obj_count);
  json_set_double(p, "timestamp", now_ms(s->agent));
  send_event(s, "HeapProfiler.lastSeenObjectId", p);
  s->tracked_at = now_ms_real();
}

static void heap_start_tracking(Session *s, int id, const Json *params) {
  (void)params;
  s->tracking = true;
  send_heap_stats(s);
  send_result(s, id, NULL);
}

static void heap_stop_tracking(Session *s, int id, const Json *params) {
  send_heap_stats(s);
  s->tracking = false;
  if (send_snapshot(s, params)) send_result(s, id, NULL);
  else send_error(s, id, "Failed to take heap snapshot");
}

/* ---- */

static void schema_domains(Session *s, int id, const Json *params) {
  static const char *const names[] = {"Runtime", "Debugger", "Profiler", "HeapProfiler", "Schema"};
  Json *r = json_object(), *list = json_array();
  (void)params;
  for (size_t i = 0; i < countof(names); i++) {
    if (!s->trusted && (i == 2 || i == 3)) continue;
    Json *e = json_object();
    json_set_string(e, "name", names[i]);
    json_set_string(e, "version", "1.3");
    json_push(list, e);
  }
  json_set(r, "domains", list);
  send_result(s, id, r);
}
