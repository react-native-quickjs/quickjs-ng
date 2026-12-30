/* The domain Debugger: scripts, breakpoints, stepping, pauses, and the stacks
   that led to what runs later. Part of quickjs-cdp.c. */

static const char kNotEnabled[] = "Debugger agent is not enabled";
static const char kNotPaused[] = "Can only perform operation while paused.";

static bool is_paused(const Session *s) {
  return s->agent->paused && (s->shared || s->agent->paused_group == s->group);
}

static bool can_pause(const Session *s) {
  return s->debugger_enabled && !s->skip_pauses && !s->skip_by_host;
}

/* Has a session of the group its breakpoints, and the statement `debugger`, switched on? */
static bool breakpoints_count(QJSCDPAgent *agent, int group) {
  EACH_SESSION(s, agent, group)
    if (can_pause(s) && s->breakpoints_active) return true;
  return false;
}

/* Statements call the agent only while somebody waits for one. */
static void update_armed(QJSCDPAgent *agent) {
  bool armed = false;
  for (const Session *s = agent->sessions; s; s = s->next)
    if (!s->dead && s->debugger_enabled) armed = true;
  JS_SetDebugWasm(agent->rt, armed);
  armed = armed && (agent->nplaces || agent->step != STEP_NONE ||
                    agent->pause_next || agent->pause_task || agent->waits_for ||
                    agent->ninstrumented || agent->restarting || agent->terminating || agent->no_memory || agent->pause_async || agent->to_place.script);
  for (int i = 0; i < agent->ncontexts; i++)
    JS_SetDebugTraceArmed(agent->contexts[i]->ctx, armed && agent->tracing);
}

/* ---- scripts ---- */

static bool is_before(int line, int col, int line2, int col2) {
  return line < line2 || (line == line2 && col < col2);
}

static Script *script_by_id(QJSCDPAgent *agent, uint32_t id) {
  int lo = 0, hi = agent->nscripts;
  while (lo < hi) {
    const int mid = (lo + hi) / 2;
    if (agent->scripts[mid]->id < id) lo = mid + 1;
    else hi = mid;
  }
  if (lo < agent->nscripts && agent->scripts[lo]->id == id)
    return agent->scripts[lo];
  for (size_t i = 0; id && i < countof(agent->hidden); i++)
    if (agent->hidden[i].id == id) return &agent->hidden[i];
  return NULL;
}

/* The script that a session knows by that text. */
static Script *known_script(Session *s, const char *id) {
  Script *k = id ? script_by_id(s->agent, (uint32_t)strtoul(id, NULL, 10)) : NULL;
  return k && !k->internal && (s->shared || (s->debugger_enabled && k->group == s->group)) ? k : NULL;
}

static void free_script(Script *k) {
  free(k->url);
  free(k->name);
  free(k->source);
  free(k->wasm);
  free(k->map_url);
  free(k->build_id);
  free(k->stops);
  free(k);
}

/* What comes after `name=` in the last such comment of the text: `//# name=`, or with `@`, as it was written once. */
static char *magic_comment(const char *text, size_t len, const char *name, bool old_form) {
  const size_t n = strlen(name);
  for (size_t at = len; at-- > 0;) {
    if (text[at] != name[0] || at < 4 || len - at <= n ||
        memcmp(text + at, name, n) != 0 || text[at + n] != '=')
      continue;
    const char *p = text + at - 4;
    if (p[0] != '/' || p[1] != '/' || (p[2] != '#' && !(old_form && p[2] == '@')) ||
        (p[3] != ' ' && p[3] != '\t'))
      continue;
    const char *from = text + at + n + 1, *end = text + len, *to = from;
    while (to < end && *to != '\n' && *to != '\r') to++;
    while (from < to && (*from == ' ' || *from == '\t')) from++;
    while (to > from && (to[-1] == ' ' || to[-1] == '\t')) to--;
    char *out = malloc((size_t)(to - from) + 1);
    if (!out) return NULL;
    memcpy(out, from, (size_t)(to - from));
    out[to - from] = 0;
    if (strpbrk(out, "\"' \t")) *out = 0;
    return out;
  }
  return copy_string("");
}

/* SHA-256 of the text in UTF-8, which is what V8 gives as the hash. */
typedef struct {
  uint32_t h[8];
  uint8_t block[64];
  uint64_t len;
} Sha256;

static void sha256_block(Sha256 *s) {
  static const uint32_t k[64] = {
      0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1,
      0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
      0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786,
      0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
      0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
      0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
      0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
      0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
      0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
      0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
      0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
  uint32_t w[64], v[8];
#define ROR(x, n) ((x) >> (n) | (x) << (32 - (n)))
  for (int i = 0; i < 16; i++)
    w[i] = (uint32_t)s->block[i * 4] << 24 | (uint32_t)s->block[i * 4 + 1] << 16 |
           (uint32_t)s->block[i * 4 + 2] << 8 | s->block[i * 4 + 3];
  for (int i = 16; i < 64; i++)
    w[i] = w[i - 16] + w[i - 7] +
           (ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ w[i - 15] >> 3) +
           (ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ w[i - 2] >> 10);
  memcpy(v, s->h, sizeof(v));
  for (int i = 0; i < 64; i++) {
    const uint32_t a = v[0], e = v[4];
    const uint32_t t1 = v[7] + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) +
                        ((e & v[5]) ^ (~e & v[6])) + k[i] + w[i];
    const uint32_t t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) +
                        ((a & v[1]) ^ (a & v[2]) ^ (v[1] & v[2]));
    memmove(v + 1, v, 7 * sizeof(*v));
    v[4] += t1;
    v[0] = t1 + t2;
  }
#undef ROR
  for (int i = 0; i < 8; i++) s->h[i] += v[i];
}

static void sha256_byte(Sha256 *s, uint8_t b) {
  s->block[s->len++ & 63] = b;
  if ((s->len & 63) == 0) sha256_block(s);
}

/* Walks UTF-8, a lone surrogate included. */
static unsigned next_char(const char **pp, const char *end) {
  const uint8_t *p = (const uint8_t *)*pp;
  unsigned c = *p++;
  int n = c < 0xC0 ? 0 : c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
  if (n) c &= 0x3Fu >> n;
  while (n-- > 0 && (const char *)p < end) c = c << 6 | (*p++ & 0x3F);
  *pp = (const char *)p;
  return c;
}

static const char *script_hash(Script *k) {
  if (*k->hash || !k->source) return k->hash;
  Sha256 s = {{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f,
               0x9b05688c, 0x1f83d9ab, 0x5be0cd19}, {0}, 0};
  for (size_t i = 0; i < k->len; i++) sha256_byte(&s, (uint8_t)k->source[i]);
  const uint64_t bits = s.len * 8;
  sha256_byte(&s, 0x80);
  while ((s.len & 63) != 56) sha256_byte(&s, 0);
  for (int i = 7; i >= 0; i--) sha256_byte(&s, (uint8_t)(bits >> (i * 8)));
  for (int i = 0; i < 8; i++)
    snprintf(k->hash + i * 8, 9, "%08x", (unsigned)s.h[i]);
  return k->hash;
}

/* From 0. Fills where the text ends. */
static void measure_script(Script *k) {
  int line = k->line, units = 0, total = 0;
  const char *p = k->source ? k->source : "", *end = p + k->len;
  int col = k->col;
  while (p < end) {
    const unsigned c = next_char(&p, end);
    units = c >= 0x10000 ? 2 : 1;
    total += units;
    if (c == '\n' || c == 0x2028 || c == 0x2029 ||
        (c == '\r' && (p == end || *p != '\n'))) {
      line++;
      col = 0;
    } else {
      col += units;
    }
  }
  k->end_line = line;
  k->end_col = col;
  k->units = total;
}

/* A frontend counts the places in a script that a sourceURL names from the start of the script, the engine from that of the file around it.
   From 1. */
static void shown_place(const Script *k, int *line, int *col) {
  if (!k || !k->named || k->wasm) return;
  *line -= k->line;
  if (*line == 1) *col -= k->col;
}

static void engine_place(const Script *k, int *line, int *col) {
  if (!k || !k->named || k->wasm) return;
  if (*line == 1) *col += k->col;
  *line += k->line;
}

/* The place in the text, or -1. Lines and columns from 0. A column behind the
   end of its line is that end. */
static int64_t script_offset(const Script *k, int line, int col) {
  if (!k->source || line < k->line || line > k->end_line) return -1;
  if (line == k->line) col -= k->col;
  if (col < 0) return -1;
  const char *p = k->source, *end = p + k->len;
  for (int l = k->line; l < line; l++) {
    while (p < end && *p != '\n') p++;
    if (p == end) return -1;
    p++;
  }
  const char *stop = memchr(p, '\n', (size_t)(end - p));
  if (!stop) stop = end;
  while (p < stop && col > 0) col -= next_char(&p, stop) >= 0x10000 ? 2 : 1;
  return p - k->source;
}

static void script_place(const Script *k, int64_t offset, int *line, int *col) {
  const char *p = k->source, *at = p + offset, *start = p;
  *line = k->line;
  for (; p < at; p++)
    if (*p == '\n') {
      ++*line;
      start = p + 1;
    }
  *col = start == k->source ? k->col : 0;
  while (start < at) *col += next_char(&start, at) >= 0x10000 ? 2 : 1;
}

static void keep_stops(Script *k, const JSDebugStop *stops, int n) {
  free(k->stops);
  k->nstops = 0;
  k->stops = n > 0 ? malloc(sizeof(*stops) * (size_t)n) : NULL;
  for (int i = 0; k->stops && i < n; i++) {
    JSDebugStop *last = k->nstops ? &k->stops[k->nstops - 1] : NULL;
    if (last && last->line == stops[i].line && last->col == stops[i].col &&
        last->func_line == stops[i].func_line &&
        last->func_col == stops[i].func_col) {
      /* one place for the frontend: the call at the start of a statement */
      if (last->kind == 0) last->kind = stops[i].kind;
    } else {
      k->stops[k->nstops++] = stops[i];
    }
  }
}

/* Where the program can stop in the script, in the order of its text. What the
   engine has of code that ran once goes with the code, so the text is compiled
   again when somebody asks later. */
static void need_stops(QJSCDPAgent *agent, Script *k) {
  JSDebugStop *stops = NULL;
  uint32_t id = k->id;
  JSContext *ctx = NULL;
  JSValue again = JS_UNDEFINED;
  if (k->have_stops) return;
  for (int i = 0; i < agent->ncontexts; i++)
    if (agent->contexts[i]->id == k->context) ctx = agent->contexts[i]->ctx;
  if (!ctx) return;
  if (k->wasm) {
    if (k->wasm_stops) wasm_stops(k);
    return;
  }
  k->have_stops = true;
#if QJS_EMBED
  if (!k->fresh && k->id < JS_DEBUG_OWN_SCRIPTS) {
    const bool had = JS_HasException(ctx);
    JSValue outer = had ? JS_GetException(ctx) : JS_UNDEFINED;
    agent->quiet++;
    const int added = JS_AddScriptStops(ctx, (int)k->id, &stops);
    agent->quiet--;
    if (had) JS_Throw(ctx, outer);
    if (added >= 0) {
      keep_stops(k, stops, added);
      js_free(ctx, stops);
      return;
    }
  }
#endif
  if (k->older && JS_KeepsScripts(agent->rt)) {
    agent->quiet++;
    const int n = JS_AddDebugStops(ctx, k->id, &stops);
    agent->quiet--;
    keep_stops(k, stops, n);
    js_free(ctx, stops);
    return;
  }
  if (!k->fresh && !k->module && k->source) {
    /* an exception of the program's can be on its way */
    const bool had = JS_HasException(ctx);
    JSValue outer = had ? JS_GetException(ctx) : JS_UNDEFINED;
    JSEvalOptions opt = {0};
    opt.version = JS_EVAL_OPTIONS_VERSION;
    opt.eval_flags = JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY;
    opt.filename = "";
    opt.line_num = k->line + 1;
    hide_scripts(agent);
    agent->quiet++;
    JS_SetNextScriptColumn(agent->rt, k->col + 1);
    again = JS_Eval2(ctx, k->source, k->len, &opt);
    if (JS_IsException(again)) {
      drop_exception(ctx);
      again = JS_EvalInDebugScope(ctx, -1, -1, NULL, 0, NULL);
      if (JS_IsException(again)) drop_exception(ctx);
      again = JS_UNDEFINED;
    } else {
      id = agent->last_hidden;
    }
    agent->quiet--;
    show_scripts(agent);
    if (had) JS_Throw(ctx, outer);
  }
  const int n = JS_GetDebugStops(ctx, id, &stops);
  if (n > 0) keep_stops(k, stops, n);
  js_free(ctx, stops);
  JS_FreeValue(ctx, again);
}

/* The program is to stop wherever it goes next. */
static void need_all_stops(QJSCDPAgent *agent, int group) {
  for (int i = 0; i < agent->nscripts; i++) {
    Script *k = agent->scripts[i];
    if (k->older && k->group == group) need_stops(agent, k);
  }
}

/* The first place at or behind it where the program can stop, in the innermost
   function around it; behind the last one there it is that one. From 0. */
static bool resolve_place(QJSCDPAgent *agent, Script *k, int *line, int *col) {
  if (k->failed || *line < k->line || *line > k->end_line) return false;
  need_stops(agent, k);
  const JSDebugStop *in = NULL, *found = NULL;
  for (int i = 0; i < k->nstops; i++) {
    const JSDebugStop *t = &k->stops[i];
    if (is_before(*line, *col, t->func_line - 1, t->func_col - 1) ||
        (t->func_end_line && !is_before(*line, *col, t->func_end_line - 1, t->func_end_col)))
      continue;
    if (!in || !is_before(t->func_line, t->func_col, in->func_line, in->func_col)) in = t;
  }
  /* no function has the place: what is between those of a module, or in front of a script */
  if (!in && k->wasm) return false;
  for (int i = 0; i < k->nstops; i++) {
    const JSDebugStop *t = &k->stops[i];
    /* for the line of a loop it is what is looped over, not its variable, where the program would stop in each turn */
    if (t->turn && (t->line - 1 != *line || t->col - 1 != *col)) continue;
    if (!is_before(t->line - 1, t->col - 1, *line, *col)) {
      if (!in || !in->func_end_line || is_before(t->line - 1, t->col - 1, in->func_end_line - 1, in->func_end_col)) found = t;
      break;
    }
  }
  for (int i = 0; in && !found && i < k->nstops; i++)
    if (k->stops[i].func_line == in->func_line && k->stops[i].func_col == in->func_col)
      in = &k->stops[i]; /* they are sorted */
  if (!found) found = in;
  if (!found) return false;
  *line = found->line - 1;
  *col = found->col - 1;
  return true;
}

/* ---- regular expressions ---- */

/* Runs `f(pattern, text)` of the agent's own. An exception: the text of it is in
   `*error`, if that is wanted. */
static JSValue run_pattern(
    QJSCDPAgent *agent, JSContext *ctx, const char *f, const char *pattern,
    const char *text, size_t len, char **error) {
  const bool had = JS_HasException(ctx);
  JSValue outer = had ? JS_GetException(ctx) : JS_UNDEFINED;
  agent->quiet++;
  agent->muted++;
  JSValue fn = run_internal(agent, ctx, f, strlen(f));
  JSValue args[2] = {JS_NewString(ctx, pattern), JS_NewStringLen(ctx, text, len)};
  JSValue r = JS_IsException(fn) ? JS_EXCEPTION
                                 : JS_Call(ctx, fn, JS_UNDEFINED, 2, vc(args));
  if (JS_IsException(r)) {
    JSValue e = JS_GetException(ctx);
    if (error) {
      JSValue m = JS_GetPropertyStr(ctx, e, "message");
      const char *t = JS_ToCString(ctx, m);
      *error = copy_string(t ? t : "");
      JS_FreeCString(ctx, t);
      JS_FreeValue(ctx, m);
      if (JS_HasException(ctx)) drop_exception(ctx);
    }
    JS_FreeValue(ctx, e);
  }
  JS_FreeValue(ctx, args[0]);
  JS_FreeValue(ctx, args[1]);
  JS_FreeValue(ctx, fn);
  agent->muted--;
  agent->quiet--;
  if (had) JS_Throw(ctx, outer);
  return r;
}

static bool pattern_matches(
    QJSCDPAgent *agent, const char *pattern, const char *text) {
  if (!agent->ncontexts) return false;
  JSContext *ctx = agent->contexts[0]->ctx;
  JSValue r = run_pattern(
      agent, ctx, "((p,s)=>new RegExp(p).test(s))", pattern, text, strlen(text),
      NULL);
  const bool yes = JS_IsBool(r) && JS_ToBool(ctx, r);
  if (!JS_IsException(r)) JS_FreeValue(ctx, r);
  return yes;
}

/* ---- breakpoints ---- */

enum {
  BP_URL = 1, BP_REGEX, BP_HASH, BP_SCRIPT, BP_DEBUG, BP_MONITOR, BP_ENTRY,
  BP_INSTRUMENTATION
};

static void add_place(
    Session *s, const char *bp, int type, const Script *k, int line, int col,
    const char *condition) {
  QJSCDPAgent *agent = s->agent;
  if (!grow(&agent->places, agent->nplaces, sizeof(Place))) return;
  Place *p = &agent->places[agent->nplaces++];
  memset(p, 0, sizeof(*p));
  p->session = s;
  p->bp = copy_string(bp ? bp : "");
  p->type = type;
  p->script = k->id;
  p->line = line + 1;
  p->col = col + 1;
  p->condition = condition && *condition ? copy_string(condition) : NULL;
  update_armed(agent);
}

/* Those of the breakpoint; NULL: all. */
static void remove_places(Session *s, const char *bp) {
  QJSCDPAgent *agent = s->agent;
  int n = 0;
  for (int i = 0; i < agent->nplaces; i++) {
    Place *p = &agent->places[i];
    if (p->session == s && (!bp || strcmp(p->bp, bp) == 0)) {
      free(p->bp);
      free(p->condition);
    } else {
      agent->places[n++] = *p;
    }
  }
  agent->nplaces = n;
  update_armed(agent);
}

static bool has_places(const Session *s, const char *bp) {
  for (int i = 0; i < s->agent->nplaces; i++)
    if (s->agent->places[i].session == s &&
        strcmp(s->agent->places[i].bp, bp) == 0)
      return true;
  return false;
}

/* The place it has got, or NULL. `line`, `col`: the engine's, from 0. */
static Json *place_breakpoint(
    Session *s, const char *bp, int type, Script *k, int line, int col,
    const char *condition) {
  /* another script of the same file may have it, as a page with several of them in one line */
  if (!k->wasm && (is_before(line, col, k->line, k->col) || is_before(k->end_line, k->end_col, line, col))) return NULL;
  if (!resolve_place(s->agent, k, &line, &col)) return NULL;
  add_place(s, bp, type, k, line, col, condition);
  line++, col++;
  shown_place(k, &line, &col);
  return location((int)k->id, line, col);
}

static void free_breakpoint(Breakpoint *b) {
  free(b->id);
  free(b->selector);
  free(b->condition);
  free(b->hint);
  free(b);
}

static Breakpoint *find_breakpoint(const Session *s, const char *id, int *at) {
  for (int i = 0; i < s->nbps; i++)
    if (strcmp(s->bps[i]->id, id) == 0) {
      if (at) *at = i;
      return s->bps[i];
    }
  return NULL;
}

static bool breakpoint_matches(Session *s, const Breakpoint *b, Script *k) {
  switch (b->type) {
    case BP_URL: {
      if (strcmp(k->url, b->selector) == 0) return true;
      /* a frontend that only knows "app.js" still means the server's */
      const size_t n = strlen(k->url), m = strlen(b->selector);
      return s->shared && m && m <= n && strcmp(k->url + n - m, b->selector) == 0;
    }
    case BP_REGEX: return pattern_matches(s->agent, b->selector, k->url);
    case BP_HASH: return strcmp(script_hash(k), b->selector) == 0;
    default: return false;
  }
}

enum { HINT_LENGTH = 128, HINT_SEARCH = 80 * 10 };

static uint32_t text_hash(const char *p, size_t n) {
  uint32_t h = 2166136261u;
  while (n--) h = (h ^ (uint8_t)*p++) * 16777619u;
  return h;
}

/* The text at the place the breakpoint has got, so that it finds the place
   again in the script's next version. */
static void make_hint(Breakpoint *b, const Script *k, int line, int col) {
  int from_line = b->line + 1, from_col = b->col + 1;
  line++, col++;
  engine_place(k, &line, &col);
  engine_place(k, &from_line, &from_col);
  const int64_t actual = script_offset(k, line - 1, col - 1),
                asked = script_offset(k, from_line - 1, from_col - 1);
  if (actual < 0 || asked < 0) return;
  const char *from = k->source + actual, *end = k->source + k->len;
  if (end - from > HINT_LENGTH) end = from + HINT_LENGTH;
  const char *p = from;
  while (p < end && isspace((uint8_t)*p)) p++;
  const char *to = p;
  while (to < end && *to != '\r' && *to != '\n' && *to != ';') to++;
  while (to > p && isspace((uint8_t)to[-1])) to--;
  free(b->hint);
  b->hint = malloc((size_t)(to - p) + 1);
  if (!b->hint) return;
  memcpy(b->hint, p, (size_t)(to - p));
  b->hint[to - p] = 0;
  b->prefix = -1;
  if (asked <= actual) {
    b->prefix = (int)(p - k->source - asked);
    b->prefix_hash = text_hash(k->source + asked, (size_t)b->prefix);
  }
}

static void use_hint(const Breakpoint *b, const Script *k, int *line, int *col) {
  const size_t n = b->hint ? strlen(b->hint) : 0;
  const int64_t at = script_offset(k, *line, *col);
  if (!n || at < 0) return;
  const char *text = k->source;
  const int64_t len = (int64_t)k->len;
  if (b->prefix >= 0 && at + b->prefix + (int64_t)n <= len &&
      memcmp(text + at + b->prefix, b->hint, n) == 0 &&
      text_hash(text + at, (size_t)b->prefix) == b->prefix_hash) {
    script_place(k, at + b->prefix, line, col);
    return;
  }
  int64_t best = -1;
  for (int64_t d = 0; d <= HINT_SEARCH && best < 0; d++) {
    if (at - d >= 0 && at - d + (int64_t)n <= len &&
        memcmp(text + at - d, b->hint, n) == 0)
      best = at - d;
    else if (at + d + (int64_t)n <= len && memcmp(text + at + d, b->hint, n) == 0)
      best = at + d;
  }
  if (best >= 0) script_place(k, best, line, col);
}

static Json *stack_trace(QJSCDPAgent *, JSContext *, int, int, bool);

/* Tells the session of the script, and places the breakpoints it has got. */
static void announce_script(Session *s, Script *k, JSContext *ctx) {
  QJSCDPAgent *agent = s->agent;
  Json *p = json_object(), *resolved = NULL;
  Json *trace = ctx ? stack_trace(agent, ctx, 0, 1, false) : NULL;
  const Context *c = NULL;
  for (int i = 0; i < agent->ncontexts; i++)
    if (agent->contexts[i]->id == k->context) c = agent->contexts[i];

  json_set_id(p, "scriptId", (int)k->id);
  json_set_string(p, "url", k->url);
  json_set_int(p, "startLine", k->line);
  json_set_int(p, "startColumn", k->col);
  json_set_int(p, "endLine", k->end_line);
  json_set_int(p, "endColumn", k->end_col);
  json_set_int(p, "executionContextId", k->context);
  json_set_string(p, "hash", script_hash(k));
  json_set_string(p, "buildId", k->build_id);
  if (c && c->aux && *c->aux)
    json_set(p, "executionContextAuxData", json_parse(c->aux, strlen(c->aux)));
  if (!k->failed) json_set_bool(p, "isLiveEdit", false);
  json_set_string(p, "sourceMapURL", k->map_url);
  json_set_bool(p, "hasSourceURL", k->named);
  json_set_bool(p, "isModule", k->module);
  json_set_int(p, "length", k->units);
  json_set(p, "stackTrace", trace);
  json_set_string(p, "scriptLanguage", k->wasm ? "WebAssembly" : "JavaScript");
  if (k->wasm) announce_wasm(k, p);
  /* a name of its own that the source has is not the embedder's */
  json_set_string(p, "embedderName", k->named ? k->name : k->url);
  if (k->failed) {
    send_event(s, "Debugger.scriptFailedToParse", p);
    return;
  }
  for (int i = 0; i < s->nbps; i++) {
    Breakpoint *b = s->bps[i];
    int line = b->line + 1, col = b->col + 1;
    if (!breakpoint_matches(s, b, k)) continue;
    engine_place(k, &line, &col);
    line--, col--;
    use_hint(b, k, &line, &col);
    Json *at = place_breakpoint(s, b->id, b->type, k, line, col, b->condition);
    if (!at) continue;
    Json *e = json_object();
    json_set_string(e, "breakpointId", b->id);
    json_set(e, "location", at);
    if (!resolved) resolved = json_array();
    json_push(resolved, e);
  }
  if (resolved) json_set(p, "resolvedBreakpoints", json_copy(resolved));
  send_event(s, "Debugger.scriptParsed", p);
  for (const Json *e = resolved ? resolved->first : NULL; e && !s->dead;
       e = e->next)
    send_event(s, "Debugger.breakpointResolved", json_copy(e));
  json_free(resolved);
}

static bool script_in_box(Session *s, const Script *k, int line, int col,
                          int end_line, int end_col);

/* Fills in what the frontend is told of a text. */
static void describe_text(QJSCDPAgent *agent, Script *k, const JSDebugScript *info) {
  k->len = info->source ? info->source_len : 0;
  k->source = malloc(k->len + 1);
  if (k->source) {
    memcpy(k->source, info->source ? info->source : "", k->len);
    k->source[k->len] = 0;
  } else {
    k->len = 0;
  }
  k->line = info->line - 1;
  k->col = info->col - 1;
  k->module = info->is_module;
  k->failed = info->failed;
  k->named = info->named_by_source;
  k->bytecode = info->source == NULL;
  k->map_url = magic_comment(k->source ? k->source : "", k->len, "sourceMappingURL", true);
  k->build_id = magic_comment(k->source ? k->source : "", k->len, "debugId", false);
  const char *name = info->filename ? info->filename : "";
  char *own = NULL;
  if (!k->named && (own = magic_comment(k->source ? k->source : "", k->len, "sourceURL", true)) && *own) {
    k->named = true;
    k->url = own;
    own = NULL;
  } else {
    if (info->is_eval && !k->named && strcmp(name, "<input>") == 0) name = "";
    k->url = !k->named && agent->client.script_url
                 ? agent->client.script_url(agent->client.opaque, name)
                 : NULL;
    if (!k->url) k->url = copy_string(name);
  }
  free(own);
  name = k->named && info->given_name ? info->given_name : name;
  if (info->is_eval && strcmp(name, "<input>") == 0) name = "";
  k->name = *name && agent->client.script_url ? agent->client.script_url(agent->client.opaque, name) : NULL;
  if (!k->name) k->name = copy_string(name);
  measure_script(k);
}

/* A new script stops before its first statement for a session that has asked for this, for all scripts or for those with a source map, unless
   all of it is in a black box. */
static void instrument(Session *s, Script *k) {
  if (k->failed || k->instrumented || !s->instrumentation ||
      !(s->instrumentation & 1 || *k->map_url) ||
      script_in_box(s, k, 0, 0, k->end_line, k->end_col))
    return;
  k->instrumented = true;
  s->agent->ninstrumented++;
  update_armed(s->agent);
}

/* A module has the bytes of one that the frontend knows: V8 tells of that one again. */
static bool on_known_wasm(QJSCDPAgent *agent, const Context *c, const JSDebugScript *info) {
  for (int i = 0; i < agent->nscripts; i++) {
    Script *k = agent->scripts[i];
    if (!k->wasm || k->group != c->group || k->wasm_len != info->wasm_len ||
        memcmp(k->wasm, info->wasm, k->wasm_len) != 0)
      continue;
    *info->known_as = k->id;
    k->wasm_stops |= info->wasm_stops;
    enter(agent);
    EACH_SESSION(s, agent, c->group)
      if (s->debugger_enabled) {
        announce_script(s, k, info->ctx);
        instrument(s, k);
      }
    leave(agent);
    return true;
  }
  return false;
}

static void script_lives(uint32_t id, void *opaque) {
  Script *k = script_by_id(opaque, id);
  if (k) k->alive = true;
}

/* Looks which scripts have no function any more. The oldest of those go when their texts are more than what a frontend wants to keep. */
static void forget_scripts(QJSCDPAgent *agent) {
  double limit = -1, size = 0;
  int n = 0;
  agent->new_text = 0;
  for (int i = 0; i < agent->nscripts; i++) agent->scripts[i]->alive = false;
  JS_GetDebugLiveScripts(agent->rt, script_lives, agent);
  for (int i = 0; i < agent->nscripts; i++) {
    Script *k = agent->scripts[i];
    /* of the others the engine does not know which are left */
    k->collected = !k->alive && !k->wasm && !k->bytecode && !k->fresh && !k->older && k->id < FIRST_TOLD_SCRIPT;
    if (k->collected) size += k->units * 2.0;
  }
  for (const Session *s = agent->sessions; s; s = s->next)
    if (!s->dead && s->debugger_enabled && s->cache_size > limit) limit = s->cache_size;
  if (limit < 0) return;
  for (int i = 0; i < agent->nscripts; i++) {
    Script *k = agent->scripts[i];
    if (k->collected && size > limit) {
      size -= k->units * 2.0;
      if (k->instrumented) agent->ninstrumented--;
      free_script(k);
    } else {
      agent->scripts[n++] = k;
    }
  }
  agent->nscripts = n;
}

/* The engine compiled something. */
static void on_script(const JSDebugScript *info, void *opaque) {
  QJSCDPAgent *agent = opaque;
  Context *c = agent->dead ? NULL : context_of(agent, info->ctx);
  if (agent->nscripts != 0 && info->id < JS_DEBUG_OWN_SCRIPTS) {
    /* one that got its stops later is told of again */
    const Script *known = script_by_id(agent, info->id);
    if (known && !known->internal) return;
  }
  if (agent->hidden_scripts || !c) {
    Script *h = &agent->hidden[agent->next_hidden++ % countof(agent->hidden)];
    h->id = info->id;
    h->internal = true;
    agent->last_hidden = info->id;
    return;
  }
  /* the runtime remembers it for when somebody is there */
  if (!agent->knows || script_by_id(agent, info->id)) return;
  if (info->wasm && on_known_wasm(agent, c, info)) return;
  if (info->failed) agent->failed_script = info->id;
  else if (!info->wasm) agent->last_script = info->id;
  Script *k = calloc(1, sizeof(*k));
  if (!k) return;
  if (info->is_eval && !info->named_by_source) {
    /* a program that evaluates text all the time must not fill the memory */
    int first = -1, n = 0;
    for (int i = 0; i < agent->nscripts; i++)
      if (agent->scripts[i]->temporary && ++n == 1) first = i;
    if (n >= 1000) {
      Script *old = agent->scripts[first];
      memmove(agent->scripts + first, agent->scripts + first + 1,
              sizeof(Script *) * (size_t)(--agent->nscripts - first));
      free_script(old);
    }
    k->temporary = true;
  }
  k->id = info->id;
  k->context = c->id;
  k->group = c->group;
  k->older = info->older && !info->wasm && k->id < FIRST_TOLD_SCRIPT;
  if (info->wasm) describe_wasm(k, info);
  else describe_text(agent, k, info);
  /* before it is in the list: it has no function yet */
  for (const Session *s = agent->sessions; s; s = s->next)
    if (!s->dead && s->debugger_enabled && agent->new_text > 1e6 && agent->new_text > s->cache_size / 2) {
      forget_scripts(agent);
      break;
    }
  agent->new_text += k->units * 2.0;
  if (!k->url || !k->name || !k->map_url || !k->build_id || (info->wasm && !k->wasm) ||
      !grow(&agent->scripts, agent->nscripts, sizeof(Script *))) {
    free_script(k);
    return;
  }
  /* by their ids: those that the embedder tells of have large ones, at any time */
  int at = agent->nscripts++;
  for (; at > 0 && agent->scripts[at - 1]->id > k->id; at--) agent->scripts[at] = agent->scripts[at - 1];
  agent->scripts[at] = k;
  enter(agent);
  k->fresh = k->id < FIRST_TOLD_SCRIPT && !agent->listing;
  EACH_SESSION(s, agent, c->group) {
    if (!s->debugger_enabled) continue;
    announce_script(s, k, agent->listing ? NULL : info->ctx);
    if (!agent->listing) instrument(s, k);
  }
  k->fresh = false;
  leave(agent);
}

/* ---- a frontend comes and goes ----

   With JS_KeepScripts() the runtime remembers the scripts, and the program runs
   as if there were no agent until a frontend asks for something. Then the agent
   has the runtime tell of them. New code gets stops, and that of the program has
   to be able to, while a session has the debugger on or counts what runs. */

static void know_scripts(QJSCDPAgent *agent) {
  if (agent->knows || agent->dead) return;
  agent->knows = agent->listing = true;
  for (int i = 0; i < agent->ncontexts; i++) JS_ListKeptScripts(agent->contexts[i]->ctx, on_script, agent);
  agent->listing = false;
}

/* The last session has gone, and the texts can go. Those of the embedder nobody else has. */
static void forget_known(QJSCDPAgent *agent) {
  int n = 0;
  if (!agent->knows || !JS_KeepsScripts(agent->rt)) return;
  for (const Session *s = agent->sessions; s; s = s->next)
    if (!s->dead) return;
  for (int i = 0; i < agent->nscripts; i++) {
    Script *k = agent->scripts[i];
    if (k->told || k->id >= FIRST_TOLD_SCRIPT) agent->scripts[n++] = k;
    else free_script(k);
  }
  agent->nscripts = n;
  agent->ninstrumented = 0;
  agent->knows = false;
}

static int on_statement(
    JSContext *ctx, JSAtom filename, JSAtom funcname, int line, int col,
    int flags, void *opaque);

static void update_tracing(QJSCDPAgent *agent) {
  /* a runtime without the texts could not give code its stops back, so they stay */
  bool on = !JS_KeepsScripts(agent->rt) && (agent->tracing || !agent->client.stops_on_demand);
  for (const Session *s = agent->sessions; s; s = s->next) on |= !s->dead && (s->debugger_enabled || s->coverage);
  if (on == agent->tracing) return;
  agent->tracing = on;
  agent->quiet++;
  for (int i = 0; i < agent->ncontexts; i++) {
    JSContext *ctx = agent->contexts[i]->ctx;
    JS_SetDebugTraceHandler(ctx, on ? on_statement : NULL, on ? agent : NULL);
    if (!on) JS_DropDebugStops(ctx);
  }
  agent->quiet--;
  for (int i = 0; i < agent->nscripts && !on; i++) {
    Script *k = agent->scripts[i];
    if (k->wasm || k->id >= FIRST_TOLD_SCRIPT) continue;
    k->older = true;
    k->have_stops = false;
    keep_stops(k, NULL, 0);
  }
  update_armed(agent);
}

/* ---- black boxes ---- */

static bool within_one_range(
    const Json *ranges, int line, int col, int end_line, int end_col) {
  int before = 0, before_end = 0;
  for (const Json *r = ranges ? ranges->first : NULL; r; r = r->next) {
    const int l = json_get_int(r, "lineNumber", 0),
              c = json_get_int(r, "columnNumber", 0);
    if (l < line || (l == line && c <= col)) before++;
    if (l < end_line || (l == end_line && c < end_col)) before_end++;
  }
  if (before_end < before) before_end = before;
  return before == before_end && (before & 1);
}

static bool script_in_box(Session *s, const Script *k, int line, int col,
                          int end_line, int end_col) {
  if (!s->box_pattern && !s->box_anonymous && !s->box_contexts && !s->box_ranges)
    return false;
  if (!k) return true;
  if (s->box_anonymous && !*k->url) return true;
  if (s->box_pattern && *k->url) {
    char key[16];
    snprintf(key, sizeof(key), "%u", (unsigned)k->id);
    const Json *known = json_get(s->box_cache, key);
    bool yes;
    if (known) {
      yes = known->kind == J_TRUE;
    } else {
      yes = pattern_matches(s->agent, s->box_pattern, k->url);
      if (!s->box_cache) s->box_cache = json_object();
      json_set_bool(s->box_cache, key, yes);
    }
    if (yes) return true;
  }
  if (s->box_contexts)
    for (int i = 0; i < s->agent->ncontexts; i++)
      if (s->agent->contexts[i]->id == k->context)
        for (const Json *e = s->box_contexts->first; e; e = e->next)
          if (strcmp(json_text_of(e), s->agent->contexts[i]->unique) == 0)
            return true;
  if (s->box_ranges) {
    char key[16];
    snprintf(key, sizeof(key), "%u", (unsigned)k->id);
    const Json *r = json_get(s->box_ranges, key);
    line++, col++, end_line++, end_col++;
    shown_place(k, &line, &col);
    shown_place(k, &end_line, &end_col);
    if (r) return within_one_range(r, line - 1, col - 1, end_line - 1, end_col - 1);
  }
  return false;
}

/* Does nobody want to stop in the function of the frame? */
static bool frame_in_box(QJSCDPAgent *agent, int group, const JSDebugFrameInfo *f) {
  bool any = false;
  const Script *k = NULL;
  for (Session *s = agent->sessions; s; s = s->next) {
    if (s->dead || !s->debugger_enabled || (!s->shared && s->group != group))
      continue;
    if (!any) k = script_by_id(agent, f->script_id);
    any = true;
    if (!script_in_box(s, k, f->func_line - 1, f->func_col - 1,
                       f->func_end_line - 1, f->func_end_col))
      return false;
  }
  return any;
}

/* The innermost function, or, with `all`, every one that runs. */
static bool stack_in_box(QJSCDPAgent *agent, JSContext *ctx, int group, bool all) {
  JSDebugFrameInfo f;
  bool boxed = false;
  JS_HoldDebugStack(ctx, true);
  for (int level = 0; JS_GetFrameInfoAtLevel(ctx, level, &f) == 0; level++) {
    if (f.is_native) continue;
    boxed = frame_in_box(agent, group, &f);
    if (!all || !boxed) break;
  }
  JS_HoldDebugStack(ctx, false);
  return boxed;
}

/* Is each function on the ignore list that the exception passes, up to who takes it? */
static bool path_in_box(QJSCDPAgent *agent, JSContext *ctx, int group) {
  JSDebugFrameInfo f;
  bool boxed = false;
  JS_HoldDebugStack(ctx, true);
  for (int i = 0; JS_GetDebugCatchPath(ctx, i, &f) == 0; i++) {
    if (f.is_native) continue;
    boxed = frame_in_box(agent, group, &f);
    if (!boxed) break;
  }
  JS_HoldDebugStack(ctx, false);
  return boxed;
}

/* ---- stacks across time ---- */

static void drop_stack(AsyncStack *s) {
  json_free(s->frames);
  free(s->own);
  free(s->outer_debugger);
  memset(s, 0, sizeof(*s));
}

/* The number a private property of the agent's holds, or undefined. */
static JSValue private_number(
    QJSCDPAgent *agent, JSContext *ctx, JSValueConst obj, JSValueConst key) {
  JSPropertyDescriptor d;
  (void)agent;
  if (JS_IsUndefined(key) || !JS_IsObject(obj) || JS_IsProxy(obj))
    return JS_UNDEFINED;
  JSAtom atom = JS_ValueToAtom(ctx, key);
  const int r = JS_GetOwnProperty(ctx, &d, obj, atom);
  JS_FreeAtom(ctx, atom);
  if (r < 0) drop_exception(ctx);
  if (r <= 0) return JS_UNDEFINED;
  JS_FreeValue(ctx, d.getter);
  JS_FreeValue(ctx, d.setter);
  return d.value;
}

static bool need_stack_key(QJSCDPAgent *agent, JSContext *ctx) {
  if (JS_IsUndefined(agent->stack_key)) {
    JSValue key = JS_NewPrivateSymbol(ctx, "stack");
    if (JS_IsException(key)) drop_exception(ctx);
    else agent->stack_key = key;
  }
  return !JS_IsUndefined(agent->stack_key);
}

/* Remembers the stack as it is. The oldest one makes room. `own` is taken over.
   Returns its number, or 0. */
/* Drops the oldest until `n` are left, and the tasks that came from them. */
static void keep_stacks(QJSCDPAgent *agent, int n) {
  if (!agent->stacks) return;
  for (uint32_t i = 1; i <= MAX_ASYNC_STACKS && agent->nstacks > n; i++) {
    AsyncStack *s = &agent->stacks[(agent->next_stack + i) % MAX_ASYNC_STACKS];
    if (!s->id) continue;
    drop_stack(s);
    agent->nstacks--;
  }
  int k = 0;
  for (int i = 0; i < agent->ntasks; i++)
    if (async_stack(agent, agent->tasks[i].stack)) agent->tasks[k++] = agent->tasks[i];
  agent->ntasks = k;
}

static uint32_t record_stack(
    QJSCDPAgent *agent, JSContext *ctx, const char *what, char *own, int skip) {
  const char *name = own ? own : what;
  Json *frames = agent->stacks ? capture_frames(agent, ctx, skip, trace_limit(agent)) : NULL;
  const AsyncStack *up = async_stack(agent, running_stack(agent));
  const ExternalStack *outer = outer_stack(agent);
  if (!frames || (!frames->first && !up && !outer)) {
    json_free(frames);
    free(own);
    return 0;
  }
  if (!frames->first && up && (!name || !*name || (up->what && strcmp(up->what, name) == 0))) {
    json_free(frames);
    free(own);
    return up->id;
  }
  if (++agent->next_stack == 0) agent->next_stack = 1;
  AsyncStack *s = &agent->stacks[agent->next_stack % MAX_ASYNC_STACKS];
  const uint32_t parent = up ? up->id : 0;
  if (s->id) agent->nstacks--;
  drop_stack(s);
  s->id = agent->next_stack;
  s->parent = parent;
  s->what = name;
  s->own = own;
  s->frames = frames;
  if (outer) {
    s->outer = outer->id;
    s->outer_debugger = copy_string(outer->debugger);
  }
  if (++agent->nstacks > agent->max_stacks) keep_stacks(agent, (agent->max_stacks + 1) / 2);
  return s->id;
}

void qjs_cdp_set_max_async_stacks(QJSCDPAgent *agent, int max) {
  keep_stacks(agent, 0);
  agent->max_stacks = max < 0 ? 0 : max > MAX_ASYNC_STACKS ? MAX_ASYNC_STACKS : max;
}

void qjs_cdp_count_async_stacks(const QJSCDPAgent *agent, int *stacks, int *tasks, int *recurring) {
  *stacks = agent->nstacks;
  *tasks = agent->ntasks;
  *recurring = 0;
  for (int i = 0; i < agent->ntasks; i++) *recurring += agent->tasks[i].recurring;
}

static void begin_running(QJSCDPAgent *agent, uint32_t stack) {
  if (grow(&agent->running, agent->nrunning, sizeof(uint32_t)))
    agent->running[agent->nrunning++] = stack;
}

static void end_running(QJSCDPAgent *agent) {
  if (agent->nrunning) agent->nrunning--;
}

/* Stepping into a call that something asynchronous comes from: the program goes
   on, and stops when the task runs. */
static void step_into_task(QJSCDPAgent *agent, const void *task) {
  if (!agent->pause_async) return;
  agent->pause_async = false;
  agent->step = STEP_NONE;
  agent->target_group = 0;
  agent->pause_task = task;
  update_armed(agent);
}

static void begin_task(QJSCDPAgent *agent, const void *task) {
  if (task && task == agent->pause_task) {
    agent->task_runs = true;
    agent->pause_depth = 0;
    update_armed(agent);
  }
}

static void end_task(QJSCDPAgent *agent, const void *task) {
  if (task && task == agent->pause_task) {
    agent->pause_task = NULL;
    agent->task_runs = false;
    update_armed(agent);
  }
}

/* A promise carries the number of the stack it was made on: that is where the
   program called then(), or waited. */
static void on_promise(
    JSContext *ctx, JSPromiseHookType type, JSValueConst promise,
    JSValueConst parent, void *opaque) {
  QJSCDPAgent *agent = opaque;

  if (agent->dead || type == JS_PROMISE_HOOK_RESOLVE) return;
  const void *task = JS_VALUE_GET_PTR(promise);
  if (type == JS_PROMISE_HOOK_AFTER) {
    end_task(agent, task);
    end_running(agent);
    return;
  }
  if (type == JS_PROMISE_HOOK_BEFORE) {
    JSValue v = private_number(agent, ctx, promise, agent->stack_key);
    uint32_t id = 0;
    if (JS_IsNumber(v)) JS_ToUint32(ctx, &id, v);
    begin_running(agent, id);
    begin_task(agent, task);
    return;
  }
  JSDebugFrameInfo info;
  const char *what = "await";
  bool own = false;
  if (JS_GetFrameInfoAtLevel(ctx, 0, &info) == 0 && info.is_native) {
    if (JS_IsUndefined(parent)) return;
    what = "Promise.then";
    for (int level = 0; level < 3 && JS_GetFrameInfoAtLevel(ctx, level, &info) == 0 &&
                        info.is_native; level++) {
      if (info.func_name == JS_ATOM_NULL) continue;
      const char *f = JS_AtomToCString(ctx, info.func_name);
      own = own || (f && strcmp(f, "then") != 0 && strcmp(f, "catch") != 0 && strcmp(f, "finally") != 0);
      if (f && strcmp(f, "catch") == 0) what = "Promise.catch";
      if (f && strcmp(f, "finally") == 0) what = "Promise.finally";
      JS_FreeCString(ctx, f);
    }
    if (own) return; /* a function such as Promise.all() calls then() for itself */
  }
  const uint32_t id = record_stack(agent, ctx, what, NULL, 0);
  JSAtom key = JS_ValueToAtom(ctx, agent->stack_key);
  /* an exception of the program's may be on its way */
  if (id && JS_DefinePropertyValue(ctx, promise, key, JS_NewUint32(ctx, id), 0) < 0)
    drop_exception(ctx);
  JS_FreeAtom(ctx, key);
  const Context *c = context_of(agent, ctx);
  if (*what == 'P' && c && !stack_in_box(agent, ctx, c->group, false))
    step_into_task(agent, task);
}

static void set_async_depth(Session *s, int depth) {
  QJSCDPAgent *agent = s->agent;
  int most = 0;
  s->async_depth = depth < 0 ? 0 : depth;
  for (const Session *e = agent->sessions; e; e = e->next)
    if (!e->dead && e->async_depth > most) most = e->async_depth;
  if (most == agent->async_depth) return;
  if (most > 0 && agent->async_depth == 0) {
    if (!agent->ncontexts || !need_stack_key(agent, agent->contexts[0]->ctx)) return;
    if (!agent->stacks)
      agent->stacks = calloc(MAX_ASYNC_STACKS, sizeof(AsyncStack));
    if (!agent->stacks) return;
    JS_SetDebugPromiseHook(agent->rt, on_promise, agent);
  } else if (most == 0) {
    JS_SetDebugPromiseHook(agent->rt, NULL, NULL);
    for (int i = 0; agent->stacks && i < MAX_ASYNC_STACKS; i++)
      drop_stack(&agent->stacks[i]);
    agent->nstacks = 0;
    agent->nrunning = agent->ntasks = agent->nexternal = 0;
  }
  agent->async_depth = most;
  if (agent->client.async_depth_changed)
    agent->client.async_depth_changed(agent->client.opaque, most);
}

static AsyncTask *find_task(QJSCDPAgent *agent, const void *task) {
  for (int i = 0; i < agent->ntasks; i++)
    if (agent->tasks[i].task == task) return &agent->tasks[i];
  return NULL;
}

void qjs_cdp_async_task_scheduled(
    QJSCDPAgent *agent, JSContext *ctx, const char *name, const void *task,
    bool recurring) {
  if (agent->dead) return;
  if (agent->async_depth) {
    AsyncTask *t = find_task(agent, task);
    char *own = copy_string(name ? name : "");
    const uint32_t id = own && ctx ? record_stack(agent, ctx, NULL, own, 0) : 0;
    if (!ctx) free(own);
    if (id && (t || grow(&agent->tasks, agent->ntasks, sizeof(AsyncTask)))) {
      if (!t) t = &agent->tasks[agent->ntasks++];
      t->task = task;
      t->recurring = recurring;
      t->stack = id;
    }
  }
  step_into_task(agent, task);
}

void qjs_cdp_async_task_canceled(QJSCDPAgent *agent, const void *task) {
  AsyncTask *t = agent->dead ? NULL : find_task(agent, task);
  if (t) *t = agent->tasks[--agent->ntasks];
  end_task(agent, task);
}

void qjs_cdp_async_task_started(QJSCDPAgent *agent, const void *task) {
  if (agent->dead) return;
  if (agent->async_depth) {
    const AsyncTask *t = find_task(agent, task);
    begin_running(agent, t ? t->stack : 0);
  }
  begin_task(agent, task);
}

void qjs_cdp_async_task_finished(QJSCDPAgent *agent, const void *task) {
  if (agent->dead) return;
  end_task(agent, task);
  if (!agent->async_depth) return;
  const AsyncTask *t = find_task(agent, task);
  end_running(agent);
  if (t && !t->recurring) qjs_cdp_async_task_canceled(agent, task);
}

/* ---- scopes and frames ---- */

/* A function holds on to the variables it can still reach: takes the others off, and says if any are left. */
static bool has_variables(JSContext *ctx, JSValueConst scope) {
  JSPropertyEnum *names;
  uint32_t n;
  bool any = false;
  if (JS_GetOwnPropertyNames(ctx, &names, &n, scope, JS_GPN_STRING_MASK) < 0) {
    drop_exception(ctx);
    return true;
  }
  for (uint32_t i = 0; i < n; i++) {
    JSPropertyDescriptor d;
    if (JS_GetOwnProperty(ctx, &d, scope, names[i].atom) <= 0) continue;
    if (JS_IsDebugUnavailable(d.getter)) JS_DeleteProperty(ctx, scope, names[i].atom, 0);
    else any = true;
    JS_FreeValue(ctx, d.getter);
    JS_FreeValue(ctx, d.setter);
    JS_FreeValue(ctx, d.value);
  }
  JS_FreePropertyEnum(ctx, names, n);
  return any;
}

/* The scopes of a function or a generator, as an internal property shows them. */
static JSValue scopes_of(QJSCDPAgent *agent, JSContext *ctx, JSValueConst v) {
  JSDebugScope *scopes;
  const int n = JS_GetDebugScopes(ctx, -1, v, &scopes);
  if (n < 0) drop_exception(ctx);
  if (n <= 0) return JS_UNDEFINED;
  JSValue list = bare_array(ctx);
  uint32_t k = 0;
  int own = n;
  while (own > 0 && strcmp(scopes[own - 1].kind, "local") != 0) own--;
  for (int i = 0; i < n; i++) {
    /* the frame of a generator is still there, with all its blocks; the objects of `with` and the global one are the program's */
    if (i >= own && strcmp(scopes[i].kind, "global") != 0 && strcmp(scopes[i].kind, "with") != 0 &&
        !has_variables(ctx, scopes[i].object))
      continue;
    static const struct { const char *kind, *shown; } names[] = {
        {"global", "Global"}, {"local", "Local"}, {"with", "With Block"},
        {"closure", "Closure"}, {"catch", "Catch"}, {"block", "Block"},
        {"script", "Script"}, {"eval", "Eval"}, {"module", "Module"}};
    const char *shown = "";
    for (size_t j = 0; j < countof(names); j++)
      if (strcmp(scopes[i].kind, names[j].kind) == 0) shown = names[j].shown;
    const char *of = scopes[i].name != JS_ATOM_NULL ? JS_AtomToCString(ctx, scopes[i].name) : NULL;
    char *text = of && *of && *of != '<' ? text_format("%s (%s)", shown, of) : copy_string(shown);
    JSValue e = JS_NewObjectProto(ctx, JS_NULL);
    JS_DefinePropertyValueStr(ctx, e, "description", JS_NewString(ctx, text ? text : ""), JS_PROP_C_W_E);
    JS_DefinePropertyValueStr(ctx, e, "object", JS_DupValue(ctx, scopes[i].object), JS_PROP_C_W_E);
    mark_kind(agent, ctx, e, KIND_SCOPE);
    JS_DefinePropertyValueUint32(ctx, list, k++, e, JS_PROP_C_W_E);
    free(text);
    JS_FreeCString(ctx, of);
  }
  JS_FreeDebugScopes(ctx, scopes, n);
  mark_kind(agent, ctx, list, KIND_SCOPE_LIST);
  return list;
}

static Json *scope_chain(Session *s, JSContext *ctx, int level, int script) {
  Json *chain = json_array();
  JSDebugScope *scopes;
  const int n = JS_GetDebugScopes(ctx, level, JS_UNDEFINED, &scopes);
  if (n < 0) drop_exception(ctx);
  for (int i = 0; i < n; i++) {
    const JSDebugScope *k = &scopes[i];
    Json *e = json_object();
    json_set_string(e, "type", k->kind);
    json_set(e, "object", wrap(s, ctx, k->object, "backtrace", WRAP_ID));
    const char *name = k->name != JS_ATOM_NULL ? JS_AtomToCString(ctx, k->name) : NULL;
    if (name && *name && (*name != '<' || strstr(name, "_initializer>")) && strcmp(k->kind, "global") != 0)
      json_set_string(e, "name", name);
    JS_FreeCString(ctx, name);
    const int of = k->script ? (int)k->script : script;
    const Script *text = script_by_id(s->agent, of);
    const bool whole = text && k->end_line <= 0 && strcmp(k->kind, "module") == 0; /* a module is all of its script */
    if (whole || (k->line > 0 && k->end_line > 0)) {
      int line = whole ? text->line + 1 : k->line, col = whole ? text->col + 1 : k->col,
          end_line = whole ? text->end_line + 1 : k->end_line, end_col = whole ? text->end_col + 1 : k->end_col;
      shown_place(text, &line, &col);
      shown_place(text, &end_line, &end_col);
      json_set(e, "startLocation", location(of, line, col));
      json_set(e, "endLocation", location(of, end_line, end_col));
    }
    if (!s->shared && k->variables != JS_DEBUG_SCOPE_AVAILABLE)
      json_set_string(e, "emptyReason", k->variables == JS_DEBUG_SCOPE_EMPTY ? "no-variables" : "all-unavailable");
    json_push(chain, e);
  }
  if (n > 0) JS_FreeDebugScopes(ctx, scopes, n);
  return chain;
}

static JSValue frame_this(QJSCDPAgent *agent, JSContext *ctx, int level) {
  agent->quiet++;
  JSValue v = JS_GetDebugThis(ctx, level);
  agent->quiet--;
  if (JS_IsException(v)) {
    drop_exception(ctx);
    v = JS_UNDEFINED;
  }
  return v;
}

/* `returned`: what the innermost function returns, or uninitialized. */
static Json *call_frames(Session *s, JSContext *ctx, JSValueConst returned) {
  QJSCDPAgent *agent = s->agent;
  Json *frames = json_array();
  FrameInfo f;
  int r, ordinal = 0;

  agent->quiet++;
  JS_HoldDebugStack(ctx, true);
  for (int level = 0; (r = read_frame(agent, ctx, level, &f)) >= 0; level++) {
    if (r == 0) continue;
    const Context *c = context_of(agent, f.ctx);
    JSDebugFrameInfo info;
    JS_GetFrameInfoAtLevel(ctx, level, &info);
    Json *frame = json_object();
    char id[64];
    if (s->shared)
      snprintf(id, sizeof(id), "%d", level);
    else
      snprintf(id, sizeof(id), "%lld.%d.%d", (long long)agent->isolate_id, c ? c->id : 0, ordinal);
    json_set_string(frame, "callFrameId", id);
    const char *own = info.func_name != JS_ATOM_NULL ? JS_AtomToCString(ctx, info.func_name) : NULL;
    const bool evaluated = own && strcmp(own, "<eval>") == 0;
    JS_FreeCString(ctx, own);
    if (evaluated) {
      /* a trace has a name for it, a pause has none */
      json_free(f.func);
      f.func = json_string("");
    }
    if (s->shared && f.func->len == 0 && level > 0 && info.func_line <= 1 && info.func_col <= 1)
      json_set_string(frame, "functionName", "global");
    else
      json_set(frame, "functionName", json_copy(f.func));
    int func_line = info.func_line, func_col = info.func_col;
    shown_place(script_by_id(agent, f.script_id), &func_line, &func_col);
    json_set(frame, "functionLocation", location(f.script_id, func_line, func_col));
    json_set(frame, "location", location(f.script_id, f.line, f.col));
    if (s->shared) json_set(frame, "url", json_copy(f.url));
    else json_set_string(frame, "url", "");
    if (c && (s->shared || c->group == s->group)) {
      JSValue self = frame_this(agent, f.ctx, level);
      json_set(frame, "scopeChain", scope_chain(s, f.ctx, level, f.script_id));
      json_set(frame, "this", wrap(s, f.ctx, self, "backtrace", WRAP_ID));
      JS_FreeValue(f.ctx, self);
    } else {
      Json *none = json_object();
      json_set_string(none, "type", "undefined");
      json_set(frame, "scopeChain", json_array());
      json_set(frame, "this", none);
    }
    json_set_bool(frame, "canBeRestarted", JS_CanRestartFrame(ctx, level));
    if (ordinal == 0 && !JS_IsUninitialized(returned))
      json_set(frame, "returnValue", wrap(s, f.ctx, returned, "backtrace", WRAP_ID));
    json_push(frames, frame);
    ordinal++;
    release_frame(&f);
  }
  JS_HoldDebugStack(ctx, false);
  agent->quiet--;
  return frames;
}

/* ---- pausing ---- */

static void handle_message(QJSCDPAgent *agent, void *from, const char *json, size_t len);

/* Caller holds the lock. */
static char *take_message(QJSCDPAgent *agent, void **session) {
  if (agent->queue_len == 0) return NULL;
  char *msg = agent->queue[0];
  *session = agent->queue_session[0];
  agent->queue_len--;
  memmove(agent->queue, agent->queue + 1, sizeof(char *) * (size_t)agent->queue_len);
  memmove(agent->queue_session, agent->queue_session + 1, sizeof(void *) * (size_t)agent->queue_len);
  return msg;
}

static void add_reason(Json *reasons, const char *reason, Json *data) {
  Json *e = json_object();
  json_set_string(e, "reason", reason);
  json_set(e, "auxData", data);
  json_push(reasons, e);
}

/* What stops the program. */
enum {
  WHY_EXCEPTION = 1, WHY_REJECTION = 2, WHY_ASSERT = 4, WHY_STEP = 8,
  WHY_STATEMENT = 16, WHY_ASKED = 32, WHY_INSTRUMENTATION = 64,
  WHY_MEMORY = 128
};

/* The host has the exception that ended the run. */
static void on_run_end(JSContext *ctx, void *opaque) {
  QJSCDPAgent *agent = opaque;
  (void)ctx;
  /* what the agent itself runs still asks how that ended */
  if (!agent->dead && agent->busy == 0) forget_end(agent);
}

/* What runs is ended from outside: what waits for its turn never gets it. */
static void end_run(QJSCDPAgent *agent) {
  agent->ended = true;
  update_armed(agent);
  JS_SetDebugRunEndHandler(agent->rt, on_run_end, agent);
  JS_DropPendingJobs(agent->rt);
}

/* Stops here and answers the frontends from inside the engine until one of them
   lets the program go on. True: it is to end instead. */
static bool pause_here(
    QJSCDPAgent *agent, JSContext *ctx, int group, int why,
    JSValueConst exception, bool uncaught, bool returning) {
  void *outer = agent->session;
  JSValue returned = returning ? JS_GetDebugReturnValue(ctx) : JS_UNINITIALIZED;

  agent->paused = true;
  agent->paused_group = group;
  agent->paused_ctx = ctx;
  agent->paused_depth = JS_GetStackDepth(ctx);
  agent->resumed = false;
  agent->instrumentation_pause = why == WHY_INSTRUMENTATION;
  EACH_SESSION(s, agent, group) s->stays = agent->instrumentation_pause && s->instrumentation && can_pause(s);
  agent->returning = returning && !JS_IsUninitialized(returned);
  js_mutex_lock(&agent->lock);
  agent->pause_pending = false;
  js_mutex_unlock(&agent->lock);

  EACH_SESSION(s, agent, group) {
    if (!can_pause(s)) continue;
    Json *p = json_object(), *reasons = json_array(), *hit = json_array();
    bool other = why & (WHY_STATEMENT | WHY_ASKED);
    json_free(s->skip_ranges);
    json_free(s->enter_ranges);
    s->skip_ranges = s->enter_ranges = NULL;
    if (why == WHY_INSTRUMENTATION && !s->instrumentation) {
      other = true;
    } else if (why == WHY_INSTRUMENTATION) {
      JSDebugFrameInfo f;
      Json *data = json_object();
      Script *k = JS_GetFrameInfoAtLevel(ctx, 0, &f) == 0 ? script_by_id(agent, f.script_id) : NULL;
      if (k) {
        json_set_id(data, "scriptId", (int)k->id);
        json_set_string(data, "url", k->url);
        if (*k->map_url) json_set_string(data, "sourceMapURL", k->map_url);
      }
      add_reason(reasons, "instrumentation", data);
    }
    if (why & WHY_MEMORY) add_reason(reasons, "OOM", NULL);
    if (why & WHY_ASSERT) add_reason(reasons, "assert", NULL);
    if (why & (WHY_EXCEPTION | WHY_REJECTION)) {
      agent->quiet++;
      Json *data = wrap(s, ctx, exception, "backtrace", WRAP_ID);
      agent->quiet--;
      json_set_bool(data, "uncaught", uncaught);
      add_reason(reasons, why & WHY_REJECTION ? "promiseRejection" : "exception", data);
    }
    if (why & WHY_STEP) add_reason(reasons, "step", NULL);
    for (int i = 0; i < agent->nplaces; i++) {
      const Place *b = &agent->places[i];
      if (b->session != s || !b->hit) continue;
      json_push(hit, json_string(b->bp));
      if (b->type == BP_DEBUG) add_reason(reasons, "debugCommand", NULL);
      else other = true;
    }
    /* what was asked for is for the pause after the one before a script */
    if (why != WHY_INSTRUMENTATION) {
      for (Json *e = s->reasons ? s->reasons->first : NULL; e; e = e->next)
        json_push(reasons, json_copy(e));
      json_free(s->reasons);
      s->reasons = NULL;
    }
    for (const Json *e = reasons->first; e; e = e->next)
      if (strcmp(json_text_of(json_get(e, "reason")), "other") == 0 && !json_get(e, "auxData"))
        other = false;
    if (other) {
      const bool old_words = s->shared && (why & WHY_STATEMENT) && !hit->first;
      add_reason(reasons, old_words ? "debuggerStatement" : "other", NULL);
    }
    json_set(p, "callFrames", call_frames(s, ctx, returned));
    if (reasons->first && !reasons->first->next) {
      json_set_string(p, "reason", json_text_of(json_get(reasons->first, "reason")));
      const Json *data = json_get(reasons->first, "auxData");
      if (data) json_set(p, "data", json_copy(data));
    } else if (reasons->first) {
      Json *data = json_object();
      json_set_string(p, "reason", "ambiguous");
      json_set(data, "reasons", json_copy(reasons));
      json_set(p, "data", data);
    } else {
      json_set_string(p, "reason", "other");
    }
    json_free(reasons);
    json_set(p, "hitBreakpoints", hit);
    if (agent->async_depth) {
      Json *before = stored_trace(agent, running_stack(agent), agent->async_depth);
      if (before) json_set(p, "asyncStackTrace", before);
    }
    const ExternalStack *up = outer_stack(agent);
    if (up) json_set(p, "asyncStackTraceId", stack_id(up->id, up->debugger));
    send_event(s, "Debugger.paused", p);
  }
  for (int i = 0; i < agent->nplaces; i++) agent->places[i].hit = false;
  JS_FreeValue(ctx, returned);

  bool waited = false;
  js_mutex_lock(&agent->lock);
  for (;;) {
    void *session = NULL;
    if (agent->dead) break;
    char *msg = take_message(agent, &session);
    if (msg) {
      js_mutex_unlock(&agent->lock);
      handle_message(agent, session, msg, strlen(msg));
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
  if (waited && !agent->dead && agent->wait) agent->wait(agent->wait_opaque, false);

  agent->paused = agent->instrumentation_pause = agent->returning = false;
  if (!agent->dead && agent->terminating) end_run(agent);
  agent->paused_ctx = NULL;
  agent->session = outer;
  if (!agent->dead)
    EACH_SESSION(s, agent, group) {
      if (!s->debugger_enabled) continue;
      if (why != WHY_INSTRUMENTATION) {
        json_free(s->reasons);
        s->reasons = NULL;
      }
      /* the ids of the frames and what they showed end with the pause */
      release_group(s, "backtrace");
      send_event(s, "Debugger.resumed", NULL);
    }
  update_armed(agent);
  const bool end = agent->end_program || agent->terminating;
  agent->end_program = false;
  return end;
}

static bool may_pause(QJSCDPAgent *agent, int group) {
  if (agent->paused || agent->dead || agent->quiet) return false;
  if (agent->target_group && agent->target_group != group) return false;
  for (const Session *s = agent->sessions; s; s = s->next)
    if (!s->dead && can_pause(s) && (s->shared || s->group == group)) return true;
  return false;
}

/* What an asynchronous function is waited for stays: another pause before it goes on does not end that step. */
static void forget_step(QJSCDPAgent *agent) {
  agent->step = STEP_NONE;
  agent->pause_next = agent->pause_async = agent->task_runs = false;
  agent->pause_task = NULL;
  agent->target_group = 0;
  agent->to_place.session = NULL;
  agent->to_place.script = 0;
}

static int throw_end(QJSCDPAgent *agent, JSContext *ctx) {
  agent->restarting = false;
  JS_ThrowInternalError(ctx, "Execution was terminated");
  JSValue e = JS_GetException(ctx);
  JS_SetUncatchableError(ctx, e);
  JS_Throw(ctx, e);
  return -1;
}

static void report_condition_error(QJSCDPAgent *agent, JSContext *ctx, JSValueConst e);

/* Does the condition hold in the innermost frame? */
static bool condition_holds(QJSCDPAgent *agent, JSContext *ctx, const char *condition) {
  bool holds = false;
  agent->quiet++;
  JSValue v = JS_EvalInDebugScope(ctx, 0, 0, condition, strlen(condition), "");
  if (JS_IsException(v)) {
    JSValue e = JS_GetException(ctx);
    report_condition_error(agent, ctx, e);
    JS_FreeValue(ctx, e);
  } else {
    holds = JS_ToBool(ctx, v) == 1;
    JS_FreeValue(ctx, v);
  }
  agent->quiet--;
  return holds;
}

/* How many frames are on top of the one that the program paused in */
static int frames_above(const QJSCDPAgent *agent) {
  const int n = agent->paused && agent->paused_ctx ? JS_GetStackDepth(agent->paused_ctx) - agent->paused_depth : 0;
  return n > 0 ? n : 0;
}

static void prepare_step(QJSCDPAgent *agent, JSContext *ctx, StepKind kind, int flags) {
  JSDebugFrameInfo f;
  const int group = agent->paused_group;
  const int depth = JS_GetStackDepth(ctx);
  int level = frames_above(agent);
  while (JS_GetFrameInfoAtLevel(ctx, level, &f) == 0 && f.is_native) level++;
  agent->step = kind;
  agent->target_group = group;
  agent->step_depth = agent->last_depth = depth - level;
  agent->last_line = f.line;
  agent->last_col = f.col;
  agent->ignore_line = 0;
  agent->step_called = false;
  agent->waits_for = NULL;
  if (kind == STEP_OUT || flags & JS_DEBUG_TRACE_RETURN) {
    /* out of an async function is into the one that awaits it */
    agent->waits_for = JS_GetDebugAwaiter(ctx, level);
    if (agent->waits_for) {
      agent->step = STEP_NONE;
      return;
    }
  }
  if (flags & JS_DEBUG_TRACE_RETURN) {
    /* any step at a return leads out of the function, and then it does not
       matter whether that is into its caller or into something new */
    if (kind == STEP_OUT) {
      agent->ignore_script = f.script_id;
      agent->ignore_line = f.func_line;
      agent->ignore_col = f.func_col;
    }
    agent->step = STEP_INTO;
    agent->last_depth = -1;
  } else if (kind == STEP_OVER && frame_in_box(agent, group, &f)) {
    agent->step = STEP_OUT;
  }
}

/* Is it a reason to stop that the program steps? */
static bool step_stops(QJSCDPAgent *agent, JSContext *ctx, int group, int flags,
                       int depth, const JSDebugFrameInfo *f) {
  if (agent->step == STEP_NONE) return false;
  if (depth > agent->step_depth && agent->step != STEP_INTO) {
    bool enters = false;
    if (agent->step == STEP_OVER) {
      EACH_SESSION(s, agent, group) {
        char key[16];
        snprintf(key, sizeof(key), "%u", (unsigned)f->script_id);
        const Json *r = json_get(s->enter_ranges, key);
        if (!r) continue;
        const Script *k = script_by_id(agent, f->script_id);
        int from = f->func_line, from_col = f->func_col, to = f->func_end_line, to_col = f->func_end_col + 1;
        shown_place(k, &from, &from_col);
        shown_place(k, &to, &to_col);
        enters |= within_one_range(r, from - 1, from_col - 1, to - 1, to_col - 1);
      }
    }
    if (!enters) return false;
  }
  if (frame_in_box(agent, group, f)) return false;
  if (agent->step == STEP_OUT) {
    if (depth == agent->step_depth) {
      if (flags & (JS_DEBUG_TRACE_RETURN | JS_DEBUG_TRACE_SUSPEND)) prepare_step(agent, ctx, STEP_OUT, flags);
      return false;
    }
    if (!(flags & JS_DEBUG_TRACE_SUSPEND)) return true;
  }
  if (agent->ignore_line && depth >= agent->step_depth &&
      agent->ignore_script == f->script_id && agent->ignore_line == f->func_line &&
      agent->ignore_col == f->func_col)
    return false;
  if (flags & JS_DEBUG_TRACE_SUSPEND) {
    /* it goes on when the function does */
    agent->step = STEP_NONE;
    int level = 0;
    JSDebugFrameInfo at;
    while (JS_GetFrameInfoAtLevel(ctx, level, &at) == 0 && at.is_native) level++;
    agent->waits_for = JS_AwaitDebugActivation(ctx, level);
    return false;
  }
  if (depth == agent->last_depth) {
    if (flags & JS_DEBUG_TRACE_CALL) {
      agent->step_called = true;
      return false;
    }
    /* `while (f());` is one statement that calls, however often */
    if (!flags && agent->step_called && f->line == agent->last_line && f->col == agent->last_col) return false;
  }
  bool skipped = true, any = false;
  EACH_SESSION(s, agent, group) {
    if (!s->debugger_enabled) continue;
    char key[16];
    snprintf(key, sizeof(key), "%u", (unsigned)f->script_id);
    int before = 0, line = f->line, col = f->col;
    bool same = false;
    const Json *r = json_get(s->skip_ranges, key);
    if (r) shown_place(script_by_id(agent, f->script_id), &line, &col);
    for (const Json *e = r ? r->first : NULL; e; e = e->next) {
      const int l = json_get_int(e, "lineNumber", 0), c = json_get_int(e, "columnNumber", 0);
      if (l < line - 1 || (l == line - 1 && c < col - 1)) before++;
      if (l == line - 1 && c == col - 1) same = true;
    }
    any = true;
    skipped &= same != (bool)(before & 1);
  }
  if (any && skipped) {
    agent->last_depth = depth;
    return false;
  }
  return true;
}

/* The pause for the reached limit is over: the limit is what it was. */
static void memory_is_back(QJSCDPAgent *agent) {
  agent->no_memory = false;
  JS_RestoreMemoryLimit(agent->rt);
  if (!agent->dead) update_armed(agent);
}

static int on_statement(
    JSContext *ctx, JSAtom filename, JSAtom funcname, int line, int col,
    int flags, void *opaque) {
  QJSCDPAgent *agent = opaque;
  JSDebugFrameInfo f;
  int why = 0, places = 0, hits = 0;
  bool end = false;
  (void)filename, (void)funcname;

  if (agent->paused || agent->dead || agent->quiet) return 0;
  /* the pause was in a function of the embedder, which could not end the frames itself */
  if (agent->restarting) return throw_end(agent, ctx);
  if (agent->terminating) {
    /* the end can have been asked for in what the agent ran for itself, and that is over */
    if (agent->busy == 0 && run_is_over(agent)) {
      forget_end(agent);
    } else {
      end_run(agent);
      return throw_end(agent, ctx);
    }
  }
  if (JS_GetFrameInfoAtLevel(ctx, 0, &f) < 0) return 0;
  const Context *c = context_of(agent, ctx);
  const int group = c ? c->group : 0;
  const Script *hidden = script_by_id(agent, f.script_id);
  if (!c || !may_pause(agent, group) || (hidden && hidden->internal)) return 0;
  enter(agent);

  Script *k = script_by_id(agent, f.script_id);
  if (k && k->instrumented) {
    k->instrumented = false;
    agent->ninstrumented--;
    const bool asked = agent->pause_after;
    agent->pause_after = false;
    if (pause_here(agent, ctx, group, WHY_INSTRUMENTATION, JS_UNDEFINED, false, false)) {
      agent->pause_after = asked;
      return leave(agent) ? throw_end(agent, ctx) : 0;
    }
    if (agent->pause_after) why |= WHY_ASKED;
    agent->pause_after = asked;
    if (agent->dead || !may_pause(agent, group)) {
      leave(agent);
      return 0;
    }
  }

  const int depth = JS_GetStackDepth(ctx);
  if (flags != JS_DEBUG_TRACE_CALL) agent->muted_line = 0;

  /* breakpoints: of the stops at one place the first */
  /* where an `await` or a `yield` begins to wait is no place of its own: the statement had its stop */
  const bool again = flags == JS_DEBUG_TRACE_SUSPEND ||
                     (flags == JS_DEBUG_TRACE_CALL && agent->seen_line == line &&
                      agent->seen_col == col && agent->seen_script == f.script_id &&
                      agent->seen_depth == depth);
  if (!again) {
    for (int i = 0; i < agent->nplaces && !agent->dead; i++) {
      Place *p = &agent->places[i];
      p->hit = false;
      if (p->script != f.script_id || p->line != line || p->col != col ||
          !p->session->breakpoints_active || !can_pause(p->session))
        continue;
      places++;
      if (p->condition) {
        /* it runs the program's code, which can change the list */
        char *id = copy_string(p->bp), *condition = copy_string(p->condition);
        const Session *of = p->session;
        const bool holds = id && condition && condition_holds(agent, ctx, condition);
        if (i >= agent->nplaces || agent->places[i].session != of ||
            strcmp(agent->places[i].bp, id ? id : "") != 0) {
          free(id);
          free(condition);
          i = -1;
          hits = places = 0;
          break;
        }
        free(id);
        free(condition);
        p = &agent->places[i];
        if (!holds) continue;
      }
      p->hit = true;
      hits++;
    }
    agent->seen_script = f.script_id;
    agent->seen_line = line;
    agent->seen_col = col;
    agent->seen_depth = depth;
  } else {
    for (int i = 0; i < agent->nplaces; i++) agent->places[i].hit = false;
  }
  if (agent->dead) {
    leave(agent);
    return 0;
  }
  /* continueToLocation */
  bool arrived = false;
  if (agent->to_place.script == f.script_id && agent->to_place.line == line &&
      agent->to_place.col == col && !again)
    arrived = agent->to_run ? agent->to_run == f.activation : agent->to_depth == 0 || agent->to_depth == depth;

  js_mutex_lock(&agent->lock);
  if (agent->pause_pending) why |= WHY_ASKED;
  js_mutex_unlock(&agent->lock);

  const bool boxed = frame_in_box(agent, group, &f);
  const bool stepping = agent->step != STEP_NONE;
  if (agent->pause_next || agent->task_runs) {
    if (depth < agent->pause_depth) agent->pause_depth = depth;
    if (depth > agent->pause_depth && !boxed) {
      if (agent->pause_next) why |= WHY_ASKED;
      if (agent->task_runs) why |= WHY_STEP;
    }
  }
  if (agent->waits_for && agent->waits_for == f.activation && f.is_awaited && !boxed) {
    agent->waits_for = NULL;
    why |= WHY_STEP;
  }
  if ((flags & JS_DEBUG_TRACE_DEBUGGER_STMT) && !boxed && !(places && !hits) && breakpoints_count(agent, group))
    why |= WHY_STATEMENT;
  if (step_stops(agent, ctx, group, flags, depth, &f) ||
      (stepping && (hits || why)))
    why |= WHY_STEP;
  /* also where it stops for another reason */
  if (places && !hits) {
    agent->muted_script = f.script_id;
    agent->muted_line = line;
    agent->muted_col = k && k->wasm ? col : 0;
    agent->muted_func = f.func_line;
  }
  if (arrived) why |= WHY_ASKED;
  /* wherever that is */
  if (agent->no_memory) why |= WHY_MEMORY;

  if (why || hits) {
    const bool asked_only = (why & WHY_ASKED) != 0 && agent->pause_next;
    bool told = false;
    EACH_SESSION(s, agent, group) told |= s->reasons && s->reasons->first;
    if (asked_only && told && !(arrived || flags & JS_DEBUG_TRACE_DEBUGGER_STMT))
      why &= ~WHY_ASKED; /* who asked said why */
    forget_step(agent);
    agent->stop_flags = flags;
    end = pause_here(agent, ctx, group, why, JS_UNDEFINED, false,
                     (flags & JS_DEBUG_TRACE_RETURN) != 0);
    agent->stop_flags = 0;
    if (why & WHY_MEMORY) memory_is_back(agent);
    if (flags & JS_DEBUG_TRACE_DEBUGGER_STMT) {
      agent->muted_script = f.script_id;
      agent->muted_line = line;
      agent->muted_col = 0;
      agent->muted_func = f.func_line;
    }
  }
  if (!leave(agent)) return 0;
  return end ? throw_end(agent, ctx) : 0;
}

static void remember_throw(
    QJSCDPAgent *agent, JSContext *ctx, JSValueConst exception, bool uncaught);
static void on_error(JSContext *ctx, JSValueConst error, int line, int col, void *opaque);

/* The conditions of the breakpoints there do not hold, or the program has stopped there for a `debugger`: nothing else stops it then. */
static bool is_muted(const QJSCDPAgent *agent, const JSDebugFrameInfo *f) {
  return agent->muted_line == f->line && agent->muted_script == f->script_id && agent->muted_func == f->func_line &&
         (!agent->muted_col || agent->muted_col == f->col);
}

/* The engine asks at each throw only while somebody wants to know. */
static void on_exception(
    JSContext *ctx, JSValueConst exception, int how, void *opaque) {
  const bool uncaught = (how & JS_DEBUG_UNCAUGHT) != 0;
  const bool rejection = (how & JS_DEBUG_REJECTION) != 0;
  QJSCDPAgent *agent = opaque;
  const Context *c = agent->dead ? NULL : context_of(agent, ctx);
  JSDebugFrameInfo f;
  if (!c || agent->terminating || agent->timed_out) return;
  enter(agent);
  if (!rejection && (!agent->paused || agent->quiet == 0)) remember_throw(agent, ctx, exception, uncaught);
  bool has = JS_GetFrameInfoAtLevel(ctx, 0, &f) == 0;
  int level = 0;
  /* the engine rejects promises by itself too, with nothing of the program there to show */
  while (has && f.is_native) has = JS_GetFrameInfoAtLevel(ctx, ++level, &f) == 0;
  /* what a step was to end in is left */
  if (!rejection && uncaught && (agent->step == STEP_OVER || agent->step == STEP_OUT)) {
    agent->step = STEP_NONE;
    update_armed(agent);
  }
  if (has && !agent->silent && may_pause(agent, c->group) &&
      (agent->exceptions & (uncaught ? EXC_UNCAUGHT : EXC_CAUGHT)) &&
      !is_muted(agent, &f) &&
      !path_in_box(agent, ctx, c->group)) {
    forget_step(agent);
    if (pause_here(agent, ctx, c->group, rejection || (how & JS_DEBUG_TO_PROMISE) ? WHY_REJECTION : WHY_EXCEPTION, exception, uncaught, false) && !agent->restarting) {
      agent->terminating = true;
      JS_RequestDebugInterrupt(agent->rt);
    }
    agent->restarting = false;
  }
  leave(agent);
}

static void watch_exceptions(QJSCDPAgent *agent) {
  bool on = false;
  for (const Session *s = agent->sessions; s; s = s->next)
    if (!s->dead && (!s->shared || (s->debugger_enabled && agent->exceptions)))
      on = true;
  for (int i = 0; i < agent->ncontexts; i++) {
    JSContext *ctx = agent->contexts[i]->ctx;
    JS_SetDebugExceptionHandler(ctx, on ? on_exception : NULL, on ? agent : NULL);
    JS_SetDebugErrorHandler(ctx, on ? on_error : NULL, on ? agent : NULL);
  }
}

/* The innermost frame that is not the engine's or the host's. */
static bool program_frame(JSContext *ctx, JSDebugFrameInfo *f) {
  for (int level = 0; JS_GetFrameInfoAtLevel(ctx, level, f) == 0; level++)
    if (!f->is_native) return true;
  return false;
}

static void assert_failed(QJSCDPAgent *agent, JSContext *ctx) {
  const Context *c = context_of(agent, ctx);
  JSDebugFrameInfo f;
  if (!c || !agent->exceptions || !may_pause(agent, c->group) || !program_frame(ctx, &f) || is_muted(agent, &f) ||
      stack_in_box(agent, ctx, c->group, true))
    return;
  const int why = agent->step != STEP_NONE ? WHY_ASSERT | WHY_STEP : WHY_ASSERT;
  forget_step(agent);
  if (pause_here(agent, ctx, c->group, why, JS_UNDEFINED, false, false)) {
    if (!agent->restarting) agent->terminating = true;
    JS_RequestDebugInterrupt(agent->rt);
  }
}

/* ---- time and other threads ---- */

/* The limit is reached: the program is to stop soon, and has some more until then. */
static bool on_memory(JSRuntime *rt, void *opaque) {
  QJSCDPAgent *agent = opaque;
  if (agent->dead || agent->paused || agent->quiet) return false;
  for (const Session *s = agent->sessions; s; s = s->next)
    if (!s->dead && can_pause(s)) {
      agent->no_memory = true;
      JS_RequestDebugInterrupt(rt);
      /* or at the next statement, if that comes first */
      for (int i = 0; i < agent->ncontexts && agent->tracing; i++) JS_SetDebugTraceArmed(agent->contexts[i]->ctx, true);
      return true;
    }
  return false;
}

/* The program runs and was interrupted. True: it ends. */
static bool on_interrupt(JSContext *ctx, void *opaque) {
  QJSCDPAgent *agent = opaque;
  if (agent->dead) return false;
  /* what was ended is over, and this is something new */
  if (agent->busy == 0 && run_is_over(agent)) forget_end(agent);
  if (agent->terminating && !agent->paused) {
    if (JS_GetStackDepth(ctx) == 0) {
      forget_end(agent);
      agent->cut_short = true;
      return true;
    }
    /* whatever runs before the end is reached is stopped too, and what waits for its turn never gets it */
    end_run(agent);
    JS_RequestDebugInterrupt(agent->rt);
    return true;
  }
  if (agent->restarting && !agent->paused) {
    agent->restarting = false;
    return true;
  }
  if (agent->deadline > 0) {
    if (now_ms_real() >= agent->deadline) {
      agent->timed_out = true;
      return true;
    }
    JS_RequestDebugInterrupt(agent->rt);
  }
  if (agent->client.on_interrupt && !agent->in_interrupt) {
    agent->in_interrupt = true;
    agent->client.on_interrupt(agent->client.opaque);
    agent->in_interrupt = false;
  }
  if (agent->quiet) {
    /* what the agent itself runs, as the pattern of a black box: it is the program that is to stop, after that */
    if (agent->no_memory || agent->break_now) JS_RequestDebugInterrupt(agent->rt);
    return false;
  }
  if (agent->no_memory && !agent->paused) {
    /* it stops wherever it is, or never */
    const Context *c = context_of(agent, ctx);
    JSDebugFrameInfo f;
    bool end = false;
    if (JS_GetFrameInfoAtLevel(ctx, 0, &f) == 0) {
      enter(agent);
      if (c && may_pause(agent, c->group)) {
        forget_step(agent);
        end = pause_here(agent, ctx, c->group, WHY_MEMORY, JS_UNDEFINED, false, false);
      }
      memory_is_back(agent);
      if (end) agent->restarting = false;
      if (!leave(agent) || end) return end;
    }
  }
  if (agent->break_now && !agent->paused) {
    const Context *c = context_of(agent, ctx);
    JSDebugFrameInfo f;
    if (c && may_pause(agent, c->group) && JS_GetFrameInfoAtLevel(ctx, 0, &f) == 0) {
      agent->break_now = false;
      if (!stack_in_box(agent, ctx, c->group, true)) {
        enter(agent);
        forget_step(agent);
        const bool end = pause_here(agent, ctx, c->group, WHY_ASKED, JS_UNDEFINED, false, false);
        leave(agent);
        agent->restarting = false;
        return end;
      }
    }
  }
  return false;
}

static void start_timeout(QJSCDPAgent *agent, double ms) {
  agent->timed_out = false;
  agent->deadline = now_ms_real() + ms;
  JS_RequestDebugInterrupt(agent->rt);
}

static void stop_timeout(QJSCDPAgent *agent) { agent->deadline = 0; }

/* ---- the command line ---- */

/* debug(f), monitor(f) and their opposites. */
static void command_breakpoint(
    Session *s, JSContext *ctx, JSValueConst f, bool set, bool monitor,
    JSValueConst condition) {
  uint32_t script;
  int line, col;
  char id[64];
  f = JS_GetDebugTarget(f);
  if (!s->debugger_enabled || !JS_IsFunction(ctx, f) ||
      !JS_GetDebugLocation(ctx, f, &script, &line, &col))
    return;
  snprintf(id, sizeof(id), "%d:%u.%d.%d", monitor ? BP_MONITOR : BP_DEBUG,
           (unsigned)script, line, col);
  if (!set) {
    remove_places(s, id);
    return;
  }
  Script *k = script_by_id(s->agent, script);
  if (!k || has_places(s, id)) return;
  char *text = NULL;
  if (monitor) {
    JSValue n = JS_GetPropertyStr(ctx, f, "name");
    Json *name = JS_IsString(n) ? text_of(ctx, n) : NULL;
    if (JS_IsException(n)) drop_exception(ctx);
    JS_FreeValue(ctx, n);
    text = text_format(
        "console.log(\"function %s called\" + (typeof arguments !== "
        "\"undefined\" && arguments.length > 0 ? \" with arguments: \" + "
        "Array.prototype.join.call(arguments, \", \") : \"\")) && false",
        name && name->len ? name->text : "(anonymous function)");
    json_free(name);
  } else if (JS_IsString(condition)) {
    Json *t = text_of(ctx, condition);
    text = copy_string(json_text_of(t));
    json_free(t);
  }
  line--, col--;
  need_stops(s->agent, k);
  for (int i = 0; i < k->nstops; i++)
    if (k->stops[i].func_line == line + 1 && k->stops[i].func_col == col + 1) {
      add_place(s, id, monitor ? BP_MONITOR : BP_DEBUG, k, k->stops[i].line - 1,
                k->stops[i].col - 1, text);
      break;
    }
  free(text);
}

/* ---- the methods ---- */

static void reset_boxes(Session *s) {
  json_free(s->box_cache);
  s->box_cache = NULL;
}

static void send_debugger_id(Session *s, int id) {
  Json *r = json_object();
  char text[48];
  snprintf(text, sizeof(text), "%lld.%d", (long long)s->agent->isolate_id, s->group);
  json_set_string(r, "debuggerId", text);
  send_result(s, id, r);
}

static void start_debugger(Session *s) {
  QJSCDPAgent *agent = s->agent;
  s->debugger_enabled = true;
  know_scripts(agent);
  update_tracing(agent);
  update_armed(agent);
  watch_exceptions(agent);
  s->only_asker = s->shared;
  for (int i = 0; i < agent->nscripts && !s->dead; i++) {
    Script *k = agent->scripts[i];
    bool there = s->shared;
    for (int c = 0; c < agent->ncontexts && !there; c++) there = agent->contexts[c]->id == k->context;
    if (!k->failed && !k->collected && there && (s->shared || k->group == s->group)) announce_script(s, k, NULL);
  }
  s->only_asker = false;
}

static void debugger_enable(Session *s, int id, const Json *params) {
  QJSCDPAgent *agent = s->agent;
  s->cache_size = json_get_double(params, "maxScriptsCacheSize", INFINITY);
  if (s->stopping) {
    send_error(s, id, "Debugger is stopping");
    return;
  }
  if (s->shared || !s->debugger_enabled) start_debugger(s);
  if (!s->shared && is_paused(s) && !s->dead && agent->paused_ctx) {
    Json *p = json_object();
    json_set(p, "callFrames", call_frames(s, agent->paused_ctx, JS_UNINITIALIZED));
    json_set_string(p, "reason", "other");
    json_set(p, "hitBreakpoints", json_array());
    send_event(s, "Debugger.paused", p);
  }
  if (s->shared) send_result(s, id, NULL);
  else send_debugger_id(s, id);
}

/* A pause before a script runs is over when no session holds it any more. */
static bool still_held(QJSCDPAgent *agent) {
  if (!agent->instrumentation_pause) return false;
  for (const Session *s = agent->sessions; s; s = s->next)
    if (!s->dead && s->stays) return true;
  return false;
}

static void end_pause(QJSCDPAgent *agent) {
  js_mutex_lock(&agent->lock);
  agent->resumed = true;
  js_cond_broadcast(&agent->cond);
  js_mutex_unlock(&agent->lock);
}

/* What waits to stop before it runs goes on if no session wants that now. */
static void forget_instrumented(QJSCDPAgent *agent) {
  for (int i = 0; i < agent->nscripts; i++) {
    Script *k = agent->scripts[i];
    bool wanted = false;
    if (!k->instrumented) continue;
    EACH_SESSION(s, agent, k->group) wanted |= s->instrumentation != 0;
    if (wanted) continue;
    k->instrumented = false;
    agent->ninstrumented--;
  }
}

/* The session wants nothing of the debugger any more. */
static void stop_debugger(Session *s) {
  QJSCDPAgent *agent = s->agent;
  bool any = false, wants = false;
  if (!s->debugger_enabled) return;
  for (int i = 0; i < s->nbps; i++) free_breakpoint(s->bps[i]);
  s->nbps = 0;
  remove_places(s, NULL);
  json_free(s->reasons);
  json_free(s->box_ranges);
  json_free(s->box_contexts);
  json_free(s->skip_ranges);
  json_free(s->enter_ranges);
  s->reasons = s->box_ranges = s->box_contexts = s->skip_ranges = s->enter_ranges = NULL;
  free(s->box_pattern);
  s->box_pattern = NULL;
  s->box_anonymous = s->skip_pauses = s->skip_by_host = false;
  s->instrumentation = 0;
  reset_boxes(s);
  set_async_depth(s, 0);
  s->debugger_enabled = s->stays = false;
  forget_instrumented(agent);
  for (const Session *e = agent->sessions; e; e = e->next) {
    any |= !e->dead && e->debugger_enabled;
    wants |= !e->dead && can_pause(e) && (e->shared || e->group == agent->paused_group);
  }
  bool stepped = any;
  if (any && agent->target_group == s->group) {
    stepped = false;
    EACH_SESSION(e, agent, s->group) stepped |= e->debugger_enabled;
  }
  if (!stepped) {
    forget_step(agent);
    agent->waits_for = NULL;
  }
  if (!any) agent->exceptions = 0;
  if (agent->paused && (!wants || (agent->instrumentation_pause && !still_held(agent)))) end_pause(agent);
  update_tracing(agent);
  update_armed(agent);
  watch_exceptions(agent);
}

static void debugger_disable(Session *s, int id, const Json *params) {
  (void)params;
  /* one of several frontends of a shared session does not speak for all */
  if (!s->shared) stop_debugger(s);
  send_result(s, id, NULL);
}

static bool needs_enabled(Session *s, int id) {
  if (s->debugger_enabled || s->shared) return true;
  send_error(s, id, kNotEnabled);
  return false;
}

static bool needs_paused(Session *s, int id) {
  if (is_paused(s)) return true;
  send_error(s, id, kNotPaused);
  return false;
}

void qjs_cdp_add_url_breakpoint(
    QJSCDPSession *s, const char *id, int type, const char *selector, int line,
    int column, const char *condition) {
  if (type < BP_URL || type > BP_HASH) return;
  Breakpoint *b = calloc(1, sizeof(*b));
  if (!b || !grow(&s->bps, s->nbps, sizeof(Breakpoint *))) {
    free(b);
    return;
  }
  b->id = copy_string(id);
  b->type = type;
  b->selector = copy_string(selector);
  b->condition = condition && *condition ? copy_string(condition) : NULL;
  b->line = line;
  b->col = column;
  s->bps[s->nbps++] = b;
}

static void debugger_set_breakpoint_by_url(Session *s, int id, const Json *params) {
  const char *url = json_get_string(params, "url"),
             *regex = json_get_string(params, "urlRegex"),
             *hash = json_get_string(params, "scriptHash"),
             *condition = json_get_string(params, "condition");
  const int line = json_get_int(params, "lineNumber", 0), col = json_get_int(params, "columnNumber", 0);
  if (!needs_enabled(s, id)) return;
  if (!!url + !!regex + !!hash != 1) {
    send_error(s, id, "Either url or urlRegex or scriptHash must be specified.");
    return;
  }
  if (col < 0) {
    send_error(s, id, "Incorrect column number");
    return;
  }
  const int type = url ? BP_URL : regex ? BP_REGEX : BP_HASH;
  const char *selector = url ? url : regex ? regex : hash;
  char *name = text_format("%d:%d:%d:%s", type, line, col, selector);
  if (!name) return;
  if (find_breakpoint(s, name, NULL)) {
    send_error(s, id, "Breakpoint at specified location already exists.");
    free(name);
    return;
  }
  Breakpoint *b = calloc(1, sizeof(*b));
  if (!b || !grow(&s->bps, s->nbps, sizeof(Breakpoint *))) {
    free(b);
    free(name);
    return;
  }
  b->id = name;
  b->type = type;
  b->selector = copy_string(selector);
  b->condition = condition && *condition ? copy_string(condition) : NULL;
  b->line = line;
  b->col = col;
  Json *found = json_array(), *r = json_object();
  json_set_string(r, "breakpointId", name);
  for (int i = 0; i < s->agent->nscripts; i++) {
    Script *k = s->agent->scripts[i];
    int l = line + 1, c = col + 1;
    if ((!s->shared && k->group != s->group) || k->failed || !breakpoint_matches(s, b, k)) continue;
    engine_place(k, &l, &c);
    l--, c--;
    use_hint(b, k, &l, &c);
    Json *at = place_breakpoint(s, name, type, k, l, c, condition);
    if (!at) continue;
    if (type != BP_REGEX)
      make_hint(b, k, json_get_int(at, "lineNumber", 0), json_get_int(at, "columnNumber", 0));
    json_push(found, at);
  }
  s->bps[s->nbps++] = b;
  json_set(r, "locations", found);
  send_result(s, id, r);
}

static void debugger_set_breakpoint(Session *s, int id, const Json *params) {
  const Json *at = json_get(params, "location");
  const char *script = json_get_string(at, "scriptId");
  int line = json_get_int(at, "lineNumber", 0), col = json_get_int(at, "columnNumber", 0);
  if (!needs_enabled(s, id)) return;
  char *name = text_format("%d:%d:%d:%s", BP_SCRIPT, line, col, script ? script : "");
  Script *k = known_script(s, script);
  line++, col++;
  engine_place(k, &line, &col);
  line--, col--;
  if (name && has_places(s, name)) {
    send_error(s, id, "Breakpoint at specified location already exists.");
  } else {
    Json *place = name && k ? place_breakpoint(s, name, BP_SCRIPT, k, line, col,
                                               json_get_string(params, "condition")) : NULL;
    if (!place) {
      send_error(s, id, "Could not resolve breakpoint");
    } else {
      Json *r = json_object();
      json_set_string(r, "breakpointId", name);
      json_set(r, "actualLocation", place);
      send_result(s, id, r);
    }
  }
  free(name);
}

static void debugger_breakpoint_on_call(Session *s, int id, const Json *params) {
  if (!needs_enabled(s, id)) return;
  Object *o = find_object(s, id, json_get_string(params, "objectId"));
  uint32_t script = 0;
  int line = 0, col = 0;
  if (!o) return;
  if (!JS_IsFunction(o->ctx, o->value)) {
    send_error(s, id, "Could not find function with given id");
    return;
  }
  char name[64];
  const bool known = JS_GetDebugLocation(o->ctx, o->value, &script, &line, &col);
  snprintf(name, sizeof(name), "%d:%u.%d.%d", BP_ENTRY, (unsigned)script, line, col);
  if (known && has_places(s, name)) {
    send_error(s, id, "Breakpoint at specified location already exists.");
    return;
  }
  Script *k = known ? script_by_id(s->agent, script) : NULL;
  if (k) {
    need_stops(s->agent, k);
    for (int i = 0; i < k->nstops; i++)
      if (k->stops[i].func_line == line && k->stops[i].func_col == col) {
        add_place(s, name, BP_ENTRY, k, k->stops[i].line - 1, k->stops[i].col - 1,
                  json_get_string(params, "condition"));
        break;
      }
  }
  Json *r = json_object();
  json_set_string(r, "breakpointId", name);
  send_result(s, id, r);
}

static void debugger_instrumentation(Session *s, int id, const Json *params) {
  const char *what = json_get_string(params, "instrumentation");
  const int bit = what && strcmp(what, "beforeScriptExecution") == 0 ? 1 : 2;
  if (!needs_enabled(s, id)) return;
  if (s->instrumentation & bit) {
    send_error(s, id, "Instrumentation breakpoint is already enabled.");
    return;
  }
  s->instrumentation |= bit;
  char *name = text_format("%d:%s", BP_INSTRUMENTATION, what ? what : "");
  Json *r = json_object();
  json_set_string(r, "breakpointId", name);
  free(name);
  send_result(s, id, r);
}

static void debugger_remove_breakpoint(Session *s, int id, const Json *params) {
  const char *name = json_get_string(params, "breakpointId");
  int at;
  if (!needs_enabled(s, id)) return;
  if (name) {
    if (find_breakpoint(s, name, &at)) {
      free_breakpoint(s->bps[at]);
      memmove(s->bps + at, s->bps + at + 1, sizeof(Breakpoint *) * (size_t)(--s->nbps - at));
    } else if (atoi(name) == BP_INSTRUMENTATION) {
      s->instrumentation &= strstr(name, "WithSourceMap") ? ~2 : ~1;
      forget_instrumented(s->agent);
    }
    remove_places(s, name);
  }
  send_result(s, id, NULL);
}

static void debugger_possible_breakpoints(Session *s, int id, const Json *params) {
  const Json *start = json_get(params, "start"), *end = json_get(params, "end");
  const char *script = json_get_string(start, "scriptId");
  int line = json_get_int(start, "lineNumber", 0), col = json_get_int(start, "columnNumber", 0), end_line = 0, end_col = 0;
  if (line < 0 || col < 0) {
    send_error(s, id, "start.lineNumber and start.columnNumber should be >= 0");
    return;
  }
  if (end) {
    const char *other = json_get_string(end, "scriptId");
    if (!other || !script || strcmp(other, script) != 0) {
      send_error(s, id, "Locations should contain the same scriptId");
      return;
    }
    end_line = json_get_int(end, "lineNumber", 0);
    end_col = json_get_int(end, "columnNumber", 0);
    if (end_line < 0 || end_col < 0) {
      send_error(s, id, "end.lineNumber and end.columnNumber should be >= 0");
      return;
    }
  }
  Script *k = known_script(s, script);
  if (!k) {
    send_error(s, id, "Script not found");
    return;
  }
  bool alive = false;
  for (int i = 0; i < s->agent->ncontexts; i++) alive |= s->agent->contexts[i]->id == k->context;
  if (!alive) {
    send_error(s, id, "Cannot retrive script context");
    return;
  }
  line++, col++, end_line++, end_col++;
  engine_place(k, &line, &col);
  engine_place(k, &end_line, &end_col);
  line--, col--, end_line--, end_col--;
  if (!end) {
    end_line = INT32_MAX;
  } else if (!k->wasm && is_before(k->end_line, k->end_col, end_line, end_col)) {
    /* the end of the script itself is no more within */
    end_line = k->end_line;
    end_col = k->end_col;
  }
  need_stops(s->agent, k);
  const JSDebugStop *only = NULL;
  if (json_is_true(params, "restrictToFunction"))
    /* the innermost function around the place: the one that starts last */
    for (int i = 0; i < k->nstops; i++) {
      const JSDebugStop *t = &k->stops[i];
      if (t->func_line - 1 > line || (t->func_line - 1 == line && t->func_col - 1 > col)) continue;
      bool behind = false;
      for (int j = k->nstops - 1; j >= 0 && !behind; j--) {
        const JSDebugStop *u = &k->stops[j];
        if (u->func_line != t->func_line || u->func_col != t->func_col) continue;
        behind = u->line - 1 > line || (u->line - 1 == line && u->col - 1 >= col);
        break;
      }
      if (behind && (!only || t->func_line > only->func_line ||
                     (t->func_line == only->func_line && t->func_col > only->func_col)))
        only = t;
    }
  Json *r = json_object(), *list = json_array();
  int n = 0;
  for (int i = 0; i < k->nstops && n < 1000; i++) {
    const JSDebugStop *t = &k->stops[i];
    if (t->line - 1 < line || (t->line - 1 == line && t->col - 1 < col)) continue;
    if (t->line - 1 > end_line || (t->line - 1 == end_line && t->col - 1 >= end_col)) break;
    if (only && (t->func_line != only->func_line || t->func_col != only->func_col)) continue;
    /* one for each place: the first of those that are more than a statement */
    bool told = false;
    for (int j = i - 1; j >= 0 && k->stops[j].line == t->line && k->stops[j].col == t->col && !told; j--)
      told = t->kind == 0 || k->stops[j].kind != 0;
    for (int j = i + 1; t->kind == 0 && j < k->nstops && k->stops[j].line == t->line && k->stops[j].col == t->col && !told; j++)
      told = k->stops[j].kind != 0;
    if (told) continue;
    int at_line = t->line, at_col = t->col;
    shown_place(k, &at_line, &at_col);
    Json *e = location((int)k->id, at_line, at_col);
    if (t->kind == JS_DEBUG_TRACE_CALL) json_set_string(e, "type", "call");
    if (t->kind == JS_DEBUG_TRACE_RETURN) json_set_string(e, "type", "return");
    if (t->kind == JS_DEBUG_TRACE_DEBUGGER_STMT) json_set_string(e, "type", "debuggerStatement");
    json_push(list, e);
    n++;
  }
  json_set(r, "locations", list);
  send_result(s, id, r);
}

static void debugger_breakpoints_active(Session *s, int id, const Json *params) {
  const bool active = json_get_bool(params, "active", true);
  if (s->breakpoints_active != active) {
    s->breakpoints_active = active;
    if (!active && s->reasons) {
      json_free(s->reasons);
      s->reasons = NULL;
      s->agent->pause_next = false;
    }
  }
  send_result(s, id, NULL);
}

static void debugger_skip_pauses(Session *s, int id, const Json *params) {
  s->skip_pauses = json_get_bool(params, "skip", false);
  send_result(s, id, NULL);
}

/* Asks for a pause as soon as a function is called; or right now, if the
   program runs. */
static void ask_next_call(QJSCDPAgent *agent, int group) {
  if (agent->paused) return;
  need_all_stops(agent, group);
  agent->pause_next = true;
  agent->target_group = group;
  agent->pause_depth = agent->ncontexts ? JS_GetStackDepth(agent->contexts[0]->ctx) : 0;
  update_armed(agent);
}

static void debugger_pause(Session *s, int id, const Json *params) {
  QJSCDPAgent *agent = s->agent;
  (void)params;
  if (!needs_enabled(s, id)) return;
  if (agent->paused) {
    if (agent->instrumentation_pause) agent->pause_after = true;
  } else if (agent->ncontexts && JS_GetStackDepth(agent->contexts[0]->ctx) > 0) {
    agent->break_now = true;
    JS_HurryDebugInterrupt(agent->rt);
  } else {
    if (!s->reasons) s->reasons = json_array();
    add_reason(s->reasons, "other", NULL);
    ask_next_call(agent, s->group);
  }
  send_result(s, id, NULL);
}

static void go_on(Session *s, int id, StepKind kind) {
  QJSCDPAgent *agent = s->agent;
  release_group(s, "backtrace");
  if (kind != STEP_NONE) need_all_stops(agent, s->group);
  if (kind != STEP_NONE && agent->paused_ctx && !agent->instrumentation_pause)
    prepare_step(agent, agent->paused_ctx, kind, agent->stop_flags);
  send_result(s, id, NULL);
  s->stays = false;
  if (!agent->dead && !still_held(agent)) end_pause(agent);
}

static bool read_ranges(Session *s, int id, const Json *list, Json **out) {
  *out = NULL;
  if (!list || list->kind != J_ARRAY || !list->first) return true;
  Json *all = json_object();
  const char *error = NULL;
  for (const Json *r = list->first; r && !error; r = r->next) {
    const char *script = json_get_string(r, "scriptId");
    Script *k = known_script(s, script);
    if (!k) {
      error = "No script with passed id.";
      break;
    }
    char key[16];
    snprintf(key, sizeof(key), "%u", (unsigned)k->id);
    Json *at = (Json *)json_get(all, key);
    if (!at) {
      json_set(all, key, json_array());
      at = (Json *)json_get(all, key);
    }
    for (int i = 0; i < 2 && !error; i++) {
      const Json *p = json_get(r, i ? "end" : "start");
      const int l = json_get_int(p, "lineNumber", -1), c = json_get_int(p, "columnNumber", -1);
      if (l < 0) error = "Position missing 'line' or 'line' < 0.";
      else if (c < 0) error = "Position missing 'column' or 'column' < 0.";
      else json_push(at, json_copy(p));
    }
  }
  for (const Json *at = all->first; at && !error; at = at->next) {
    int l = -1, c = -1;
    for (const Json *p = at->first; p; p = p->next) {
      const int l2 = json_get_int(p, "lineNumber", 0), c2 = json_get_int(p, "columnNumber", 0);
      if (l2 < l || (l2 == l && c2 <= c))
        error = "Input positions array is not sorted or contains duplicate values.";
      l = l2, c = c2;
    }
  }
  if (error) {
    json_free(all);
    send_error(s, id, error);
    return false;
  }
  *out = all;
  return true;
}

static void debugger_resume(Session *s, int id, const Json *params) {
  if (!needs_paused(s, id)) return;
  if (json_is_true(params, "terminateOnResume")) {
    if (!s->trusted) {
      send_error(s, id, "`terminateOnResume` is not allowed for untrusted clients");
      return;
    }
    s->agent->end_program = true;
  }
  go_on(s, id, STEP_NONE);
}

static void debugger_step_over(Session *s, int id, const Json *params) {
  Json *skip, *enter_in;
  if (!needs_paused(s, id) || !read_ranges(s, id, json_get(params, "skipList"), &skip)) return;
  if (!read_ranges(s, id, json_get(params, "enterRanges"), &enter_in)) {
    json_free(skip);
    return;
  }
  json_free(s->skip_ranges);
  json_free(s->enter_ranges);
  s->skip_ranges = skip;
  s->enter_ranges = enter_in;
  go_on(s, id, STEP_OVER);
}

static void debugger_step_into(Session *s, int id, const Json *params) {
  Json *skip;
  if (!needs_paused(s, id) || !read_ranges(s, id, json_get(params, "skipList"), &skip)) return;
  json_free(s->skip_ranges);
  s->skip_ranges = skip;
  s->agent->pause_async = json_is_true(params, "breakOnAsyncCall");
  go_on(s, id, STEP_INTO);
}

static void debugger_step_out(Session *s, int id, const Json *params) {
  (void)params;
  if (needs_paused(s, id)) go_on(s, id, STEP_OUT);
}

static void debugger_continue_to(Session *s, int id, const Json *params) {
  QJSCDPAgent *agent = s->agent;
  const Json *at = json_get(params, "location");
  const char *frames = json_get_string(params, "targetCallFrames");
  int line = json_get_int(at, "lineNumber", 0), col = json_get_int(at, "columnNumber", 0);
  if (!needs_enabled(s, id) || !needs_paused(s, id)) return;
  Script *k = known_script(s, json_get_string(at, "scriptId"));
  line++, col++;
  engine_place(k, &line, &col);
  line--, col--;
  if (!k || !resolve_place(agent, k, &line, &col)) {
    send_error(s, id, "Cannot continue to specified location");
    return;
  }
  agent->to_place.script = k->id;
  agent->to_place.line = line + 1;
  agent->to_place.col = col + 1;
  agent->to_depth = frames && strcmp(frames, "current") == 0 && agent->paused_ctx
                        ? agent->paused_depth : 0;
  /* an async function goes on at another depth */
  JSDebugFrameInfo f;
  agent->to_run = agent->to_depth && JS_GetFrameInfoAtLevel(agent->paused_ctx, frames_above(agent), &f) == 0 ? f.activation : NULL;
  go_on(s, id, STEP_NONE);
}

static void debugger_exceptions(Session *s, int id, const Json *params) {
  static const char *const states[] = {"none", "caught", "uncaught", "all"};
  const char *state = json_get_string(params, "state");
  if (!needs_enabled(s, id)) return;
  for (int i = 0; state && i < (int)countof(states); i++)
    if (strcmp(state, states[i]) == 0) {
      s->agent->exceptions = i; /* a state's place is its EXC_* bits */
      watch_exceptions(s->agent);
      send_result(s, id, NULL);
      return;
    }
  char *text = text_format("Unknown pause on exceptions mode: %s", state ? state : "");
  send_error(s, id, text ? text : "Unknown pause on exceptions mode");
  free(text);
}

/* The engine's number of the frame. -1: the request is answered. */
static int wanted_frame(Session *s, int id, const Json *params, JSContext **pctx, const char *missing) {
  const char *name = json_get_string(params, "callFrameId");
  long long isolate = 0;
  int context = 0, ordinal = 0;
  JSDebugFrameInfo f;
  JSContext *ctx = s->agent->paused_ctx;
  if (s->shared) {
    ordinal = (name ? atoi(name) : 0) + frames_above(s->agent);
    if (ctx && JS_GetFrameInfoAtLevel(ctx, ordinal, &f) == 0 && !f.is_native) {
      *pctx = f.realm;
      return ordinal;
    }
    send_error(s, id, "Could not find call frame with given id");
    return -1;
  }
  if (!name || sscanf(name, "%lld.%d.%d", &isolate, &context, &ordinal) != 3) {
    send_error(s, id, "Invalid call frame id");
    return -1;
  }
  if (isolate != s->agent->isolate_id || !context_by_id(s, context)) {
    send_error(s, id, "Cannot find context with specified id");
    return -1;
  }
  FrameInfo k;
  int r, found = -1;
  if (ctx) JS_HoldDebugStack(ctx, true);
  for (int level = frames_above(s->agent); ctx && (r = read_frame(s->agent, ctx, level, &k)) >= 0; level++) {
    if (r == 0) continue;
    JSContext *of = k.ctx;
    const Context *c = context_of(s->agent, of);
    release_frame(&k);
    if (ordinal-- > 0) continue;
    if (!c || c->id != context) break;
    *pctx = of;
    found = level;
    break;
  }
  if (ctx) JS_HoldDebugStack(ctx, false);
  if (found >= 0) return found;
  send_error(s, id, missing);
  return -1;
}

static void debugger_evaluate(Session *s, int id, const Json *params) {
  QJSCDPAgent *agent = s->agent;
  const char *text = json_get_string(params, "expression");
  const char *group = json_get_string(params, "objectGroup");
  JSContext *ctx;
  if (!needs_paused(s, id)) return;
  const int level = wanted_frame(s, id, params, &ctx, "Could not find call frame with given id");
  if (level < 0) return;
  const bool silent = json_is_true(params, "silent");
  const bool no_effect = json_is_true(params, "throwOnSideEffect");
  const double timeout = json_get_double(params, "timeout", -1);
  const int scope = json_get_int(params, "scopeNumber", 0);
  if (scope) {
    JSDebugScope *scopes;
    const int n = JS_GetDebugScopes(ctx, level, JS_UNDEFINED, &scopes);
    if (n < 0) drop_exception(ctx);
    else JS_FreeDebugScopes(ctx, scopes, n);
    if (scope < 0 || scope >= n) {
      send_error(s, id, "Could not find scope with given number");
      return;
    }
  }
  JSValue commands = JS_UNDEFINED;
  JS_DupContext(ctx);
  if (json_is_true(params, "includeCommandLineAPI") && s->trusted)
    commands = install_commands(s, ctx, no_effect);
  if (JS_IsException(commands)) {
    JS_FreeContext(ctx);
    send_error(s, id, NO_COMMANDS);
    return;
  }
  agent->muted += silent;
  agent->silent += silent;
  if (timeout >= 0) start_timeout(agent, timeout);
  if (no_effect) begin_quiet(agent);
  JS_SetDebugPrivateNames(agent->rt, true);
  JSValue v = JS_EvalInDebugScope(ctx, level, scope, text ? text : "", text ? strlen(text) : 0, "");
  JS_SetDebugPrivateNames(agent->rt, false);
  if (no_effect) v = end_quiet(agent, ctx, v);
  if (timeout >= 0) stop_timeout(agent);
  agent->silent -= silent;
  agent->muted -= silent;
  remove_commands(ctx, commands);
  const WrapOptions opt = {json_is_true(params, "returnByValue") ? WRAP_JSON
                           : json_is_true(params, "generatePreview") ? WRAP_PREVIEW : WRAP_ID, 0, NULL};
  agent->answer_quietly = no_effect;
  send_evaluation(s, id, ctx, v, group, &opt);
  JS_FreeContext(ctx);
}

static void debugger_scope_chain(Session *s, int id, const Json *params) {
  JSContext *ctx;
  JSDebugFrameInfo f;
  if (!needs_enabled(s, id) || !needs_paused(s, id)) return;
  const int level = wanted_frame(s, id, params, &ctx, "Could not find call frame with given id");
  if (level < 0) return;
  JS_GetFrameInfoAtLevel(ctx, level, &f);
  Json *r = json_object();
  json_set(r, "scopeChain", scope_chain(s, ctx, level, (int)f.script_id));
  send_result(s, id, r);
}

static void debugger_set_variable(Session *s, int id, const Json *params) {
  JSContext *ctx;
  JSDebugScope *scopes;
  JSValue v;
  if (!needs_enabled(s, id) || !needs_paused(s, id)) return;
  const int level = wanted_frame(s, id, params, &ctx, "Could not find call frame with given id");
  if (level < 0) return;
  if (!call_argument(s, id, ctx, json_get(params, "newValue"), &v)) return;
  const int scope = json_get_int(params, "scopeNumber", 0);
  const int n = JS_GetDebugScopes(ctx, level, JS_UNDEFINED, &scopes);
  if (n < 0) drop_exception(ctx);
  else JS_FreeDebugScopes(ctx, scopes, n);
  const char *name = json_get_string(params, "variableName");
  if (scope < 0 || scope >= n) {
    JS_FreeValue(ctx, v);
    send_error(s, id, "Could not find scope with given number");
    return;
  }
  s->agent->quiet++;
  const int r = JS_SetDebugScopeVariable(ctx, level, JS_UNDEFINED, scope, name ? name : "", v);
  s->agent->quiet--;
  if (JS_HasException(ctx)) drop_exception(ctx);
  if (r < 0) send_error_code(s, id, -32603, "Internal error", NULL);
  else send_result(s, id, NULL);
}

static void debugger_set_return(Session *s, int id, const Json *params) {
  QJSCDPAgent *agent = s->agent;
  JSValue v;
  if (!needs_enabled(s, id) || !needs_paused(s, id)) return;
  if (!agent->returning) {
    send_error(s, id, "Could not update return value at non-return position");
    return;
  }
  if (!call_argument(s, id, agent->paused_ctx, json_get(params, "newValue"), &v)) return;
  JS_SetDebugReturnValue(agent->paused_ctx, v);
  send_result(s, id, NULL);
}

static void debugger_restart_frame(Session *s, int id, const Json *params) {
  const char *mode = json_get_string(params, "mode");
  JSContext *ctx;
  if (!needs_paused(s, id)) return;
  if (!mode) {
    send_error(s, id, "Restarting frame without 'mode' not supported");
    return;
  }
  if (strcmp(mode, "StepInto") != 0) {
    send_invalid(s, id, "'StepInto' is the only valid mode");
    return;
  }
  const int level = wanted_frame(s, id, params, &ctx, "Restarting frame failed");
  if (level < 0) return;
  QJSCDPAgent *agent = s->agent;
  if (JS_RestartFrame(ctx, level) < 0) {
    send_error(s, id, "Restarting frame failed");
    return;
  }
  Json *r = json_object();
  json_set(r, "callFrames", json_array());
  release_group(s, "backtrace");
  /* it stops at the first place of the function */
  agent->step = STEP_INTO;
  agent->step_depth = agent->last_depth = -1;
  agent->ignore_line = 0;
  agent->end_program = agent->restarting = true; /* it ends up to that frame */
  send_result(s, id, r);
  if (!agent->dead) end_pause(agent);
}

static void debugger_async_depth(Session *s, int id, const Json *params) {
  if (!s->shared && !s->debugger_enabled && !s->runtime_enabled) {
    send_error(s, id, kNotEnabled);
    return;
  }
  set_async_depth(s, json_get_int(params, "maxDepth", 0));
  send_result(s, id, NULL);
}

static void debugger_box_patterns(Session *s, int id, const Json *params) {
  const Json *list = json_get(params, "patterns");
  QJSCDPAgent *agent = s->agent;
  const bool before = s->box_anonymous;
  char *all = NULL, *error = NULL;
  s->box_anonymous = json_is_true(params, "skipAnonymous");
  if (list && list->first) {
    DynBuf b;
    dbuf_init(&b);
    dbuf_putc(&b, '(');
    for (const Json *p = list->first; p; p = p->next) {
      if (p != list->first) dbuf_putc(&b, '|');
      dbuf_putstr(&b, json_text_of(p));
    }
    dbuf_putstr(&b, ")");
    dbuf_putc(&b, 0);
    all = copy_string(b.buf ? (char *)b.buf : "");
    dbuf_free(&b);
    if (agent->ncontexts && all) {
      JSContext *ctx = agent->contexts[0]->ctx;
      JSValue r = run_pattern(agent, ctx, "((p,s)=>new RegExp(p).test(s))", all, "", 0, &error);
      if (!JS_IsException(r)) JS_FreeValue(ctx, r);
    }
  }
  if (error) {
    /* the engine's form for programs that expect V8 names the pattern itself */
    char *text = strncmp(error, "Invalid regular expression: ", 28) == 0
                     ? text_format("Pattern parser error: Uncaught SyntaxError: %s", error)
                     : text_format("Pattern parser error: Uncaught SyntaxError: Invalid regular expression: /%s/: %s", all, error);
    s->box_anonymous = before;
    send_error(s, id, text ? text : "Pattern parser error");
    free(text);
    free(error);
    free(all);
    return;
  }
  free(s->box_pattern);
  s->box_pattern = all;
  reset_boxes(s);
  send_result(s, id, NULL);
}

static void debugger_box_contexts(Session *s, int id, const Json *params) {
  const Json *list = json_get(params, "uniqueIds");
  json_free(s->box_contexts);
  s->box_contexts = list && list->first ? json_copy(list) : NULL;
  send_result(s, id, NULL);
}

static void debugger_box_ranges(Session *s, int id, const Json *params) {
  Script *k = known_script(s, json_get_string(params, "scriptId"));
  const Json *list = json_get(params, "positions");
  const char *error = NULL;
  if (!k || !list || list->kind != J_ARRAY) {
    send_error(s, id, k ? "positions are missing" : "No script with passed id.");
    return;
  }
  int l = -1, c = -1;
  for (const Json *p = list->first; p && !error; p = p->next) {
    const int l2 = json_get_int(p, "lineNumber", -1), c2 = json_get_int(p, "columnNumber", -1);
    if (l2 < 0) error = "Position missing 'line' or 'line' < 0.";
    else if (c2 < 0) error = "Position missing 'column' or 'column' < 0.";
  }
  for (const Json *p = list->first; p && !error; p = p->next) {
    const int l2 = json_get_int(p, "lineNumber", 0), c2 = json_get_int(p, "columnNumber", 0);
    if (l2 < l || (l2 == l && c2 <= c))
      error = "Input positions array is not sorted or contains duplicate values.";
    l = l2, c = c2;
  }
  if (error) {
    send_error(s, id, error);
    return;
  }
  char key[16];
  snprintf(key, sizeof(key), "%u", (unsigned)k->id);
  if (!s->box_ranges) s->box_ranges = json_object();
  json_remove(s->box_ranges, key);
  if (list->first) json_set(s->box_ranges, key, json_copy(list));
  if (!s->box_ranges->first) {
    json_free(s->box_ranges);
    s->box_ranges = NULL;
  }
  send_result(s, id, NULL);
}

static void debugger_source(Session *s, int id, const Json *params) {
  const char *name = json_get_string(params, "scriptId");
  if (!needs_enabled(s, id)) return;
  const Script *k = known_script(s, name);
  if (!k) {
    char *text = text_format("No script for id: %s", name ? name : "");
    send_error(s, id, text ? text : "");
    free(text);
    return;
  }
  Json *r = json_object();
  json_set(r, "scriptSource", json_text(J_STRING, k->source ? k->source : "", k->len));
  if (k->wasm) set_wasm_bytes(k, r);
  send_result(s, id, r);
}

static void debugger_search(Session *s, int id, const Json *params) {
  const char *name = json_get_string(params, "scriptId"), *query = json_get_string(params, "query");
  Script *k = known_script(s, name);
  if (!k || !s->agent->ncontexts) {
    char *text = text_format("No script for id: %s", name ? name : "");
    send_error(s, id, text ? text : "");
    free(text);
    return;
  }
  JSContext *ctx = s->agent->contexts[0]->ctx;
  char *f = text_format(
      "((p,s)=>{const r=new RegExp(%s,'%s'),o=[],l=s.split('\\n');"
      "for(let i=0;i<l.length;i++){const t=l[i].replace(/\\r$/,'');"
      "if(r.test(t))o.push(i,t)}return o})",
      json_is_true(params, "isRegex") ? "p" : "p.replace(/[[\\](){}+\\-*.,?\\\\^$|]/g,'\\\\$&')",
      json_is_true(params, "caseSensitive") ? "" : "i");
  JSValue r = f ? run_pattern(s->agent, ctx, f, query ? query : "", k->source, k->len, NULL) : JS_EXCEPTION;
  free(f);
  Json *out = json_object(), *list = json_array();
  int64_t n = 0;
  if (!JS_IsException(r)) JS_GetLength(ctx, r, &n);
  for (int64_t i = 0; i + 1 < n; i += 2) {
    JSValue at = JS_GetPropertyInt64(ctx, r, i);
    Json *e = json_object();
    json_set(e, "lineNumber", NULL);
    int32_t line = 0;
    JS_ToInt32(ctx, &line, at);
    json_set_int(e, "lineNumber", line);
    json_set(e, "lineContent", text_of_free(ctx, JS_GetPropertyInt64(ctx, r, i + 1)));
    json_push(list, e);
  }
  if (!JS_IsException(r)) JS_FreeValue(ctx, r);
  json_set(out, "result", list);
  send_result(s, id, out);
}

static void debugger_set_source(Session *s, int id, const Json *params) {
  (void)params;
  if (needs_enabled(s, id)) send_error(s, id, "setScriptSource functionality no longer available");
}

static void debugger_stack_trace(Session *s, int id, const Json *params) {
  const Json *of = json_get(params, "stackTraceId");
  const char *text = json_get_string(of, "id"), *debugger = json_get_string(of, "debuggerId");
  char *end = NULL;
  const unsigned long n = text ? strtoul(text, &end, 10) : 0;
  char own[48];
  snprintf(own, sizeof(own), "%lld.%d", (long long)s->agent->isolate_id, s->group);
  if (!text || !*text || *end || n == 0 || (debugger && !strchr(debugger, '.'))) {
    send_error(s, id, "Invalid stack trace id");
    return;
  }
  Json *t = debugger && strcmp(debugger, own) != 0
                ? NULL : stored_trace(s->agent, (uint32_t)n, s->agent->async_depth + 1);
  if (!t) {
    send_error(s, id, "Stack trace with given id is not found");
    return;
  }
  Json *r = json_object();
  json_set(r, "stackTrace", t);
  send_result(s, id, r);
}

static void debugger_wasm_bytes(Session *s, int id, const Json *params) {
  const char *name = json_get_string(params, "scriptId");
  if (!needs_enabled(s, id)) return;
  const Script *k = known_script(s, name);
  if (!k || !k->wasm) {
    char *text = text_format(k ? "Script with id %s is not WebAssembly" : "No script for id: %s",
                             name ? name : "");
    send_error(s, id, text ? text : "");
    free(text);
    return;
  }
  Json *r = json_object();
  set_wasm_bytes(k, r);
  send_result(s, id, r);
}

#if QJS_CDP_WASM_TEXT
/* The text of a module. What does not fit into the answer is asked for with the number of the stream. */
static void debugger_wasm_text(Session *s, int id, const Json *params) {
  const char *name = json_get_string(params, "scriptId");
  if (!needs_enabled(s, id)) return;
  const Script *k = known_script(s, name);
  if (!k || !k->wasm) {
    char *text = text_format(k ? "Script with id %s is not WebAssembly" : "No script for id: %s", name ? name : "");
    send_error(s, id, text ? text : "");
    free(text);
    return;
  }
  Json *r = json_object();
  int64_t next = -1;
  Json *chunk = r && wat_overview(k, r) ? wat_chunk(k, 0, &next) : NULL;
  if (chunk && next >= 0) {
    if (grow(&s->texts, s->ntexts, sizeof(*s->texts))) {
      s->texts[s->ntexts++] = (WasmText){s->next_text, k->id, next};
      json_set_id(r, "streamId", (int)s->next_text++);
    } else {
      json_free(chunk);
      chunk = NULL;
    }
  }
  if (!chunk) {
    json_free(r);
    send_error(s, id, "Out of memory");
    return;
  }
  json_set(r, "chunk", chunk);
  send_result(s, id, r);
}

/* The next part, or one without lines, which ends the stream. */
static void debugger_wasm_more(Session *s, int id, const Json *params) {
  const char *name = json_get_string(params, "streamId");
  if (!needs_enabled(s, id)) return;
  for (int i = 0; name && i < s->ntexts; i++) {
    WasmText *t = &s->texts[i];
    if (t->id != (uint32_t)strtoul(name, NULL, 10)) continue;
    const Script *k = script_by_id(s->agent, t->script);
    Json *chunk = NULL;
    if (t->next >= 0 && k && k->wasm) {
      chunk = wat_chunk(k, (uint32_t)t->next, &t->next);
      if (!chunk) {
        send_error(s, id, "Out of memory");
        return;
      }
    } else {
      chunk = json_object();
      json_set(chunk, "lines", json_array());
      json_set(chunk, "bytecodeOffsets", json_array());
      s->texts[i] = s->texts[--s->ntexts];
    }
    Json *r = json_object();
    json_set(r, "chunk", chunk);
    send_result(s, id, r);
    return;
  }
  send_error(s, id, "No chunks available for stream");
}
#endif
