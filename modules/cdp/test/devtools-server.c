/*
 * Copyright (c) Ammar Ahmed.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 *
 * Runs a program that a frontend such as Chrome's DevTools can debug, as `node --inspect` does.
 *
 *   devtools-server [--port N] [--brk] [--log FILE] PROGRAM.js|PROGRAM.mjs
 *
 * It listens on 127.0.0.1 only, for HTTP (/json/list, /json/version) and WebSockets. Each connection has a thread, which reads. What it
 * reads is handled on the thread of the program: between its tasks, while it is paused, and where a running loop is interrupted.
 * With --brk the program waits for a frontend and stops at its first statement. The server goes on when the program has ended.
 * FILE gets all messages, those of the frontend with a '>' before them. This is for tests: it trusts what connects.
 */

#include "quickjs-cdp.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

typedef struct Frontend {
  int fd;
  QJSCDPSession *session;
} Frontend;

typedef struct Event {
  struct Event *next;
  Frontend *of;
  enum { CONNECTED, MESSAGE, GONE } what;
  size_t len;
  char text[];
} Event;

typedef struct Timer {
  struct Timer *next;
  int id;
  double at, every; /* every < 0: once */
  JSValue func;
} Timer;

typedef struct Rejected {
  struct Rejected *next;
  JSValue promise, reason;
  int number; /* 0: not told yet */
} Rejected;

static struct {
  JSRuntime *rt;
  JSContext *ctx;
  QJSCDPAgent *agent;
  pthread_mutex_t lock;
  pthread_cond_t cond;
  Event *first, **last;
  Timer *timers;
  int last_timer;
  Rejected *rejected;
  bool waits; /* for Runtime.runIfWaitingForDebugger */
  int port;
  const char *program;
  char id[40];
  FILE *log;
} host = {.lock = PTHREAD_MUTEX_INITIALIZER, .cond = PTHREAD_COND_INITIALIZER, .port = 9229};

static void fail(const char *what) {
  fprintf(stderr, "devtools-server: %s\n", what);
  exit(2);
}

static void *need(void *p) {
  if (!p) fail("no memory");
  return p;
}

static double now(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
}

static void write_log(char way, const char *text, size_t len) {
  if (!host.log) return;
  flockfile(host.log);
  fprintf(host.log, "%c ", way);
  fwrite(text, 1, len, host.log);
  fputc('\n', host.log);
  fflush(host.log);
  funlockfile(host.log);
}

/* ---- sockets, on the threads of the connections ---- */

static bool write_all(int fd, const void *data, size_t len) {
  const char *p = data;
  while (len) {
    const ssize_t n = send(fd, p, len, MSG_NOSIGNAL);
    if (n <= 0) return false;
    p += n;
    len -= (size_t)n;
  }
  return true;
}

static bool read_all(int fd, void *data, size_t len) {
  char *p = data;
  while (len) {
    const ssize_t n = recv(fd, p, len, 0);
    if (n <= 0) return false;
    p += n;
    len -= (size_t)n;
  }
  return true;
}

static void sha1(const uint8_t *text, size_t len, uint8_t out[20]) {
  uint32_t h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
  const size_t size = (len + 8) / 64 * 64 + 64;
  uint8_t *m = need(calloc(1, size));
  memcpy(m, text, len);
  m[len] = 0x80;
  for (int i = 0; i < 8; i++) m[size - 1 - i] = (uint8_t)((uint64_t)len * 8 >> (8 * i));
  for (size_t at = 0; at < size; at += 64) {
    uint32_t w[80], a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (int i = 0; i < 16; i++) {
      const uint8_t *p = m + at + i * 4;
      w[i] = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
    }
#define ROL(x, n) ((x) << (n) | (x) >> (32 - (n)))
    for (int i = 16; i < 80; i++) w[i] = ROL(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    for (int i = 0; i < 80; i++) {
      const uint32_t f = i < 20 ? (b & c) | (~b & d) : i < 40 || i >= 60 ? b ^ c ^ d : (b & c) | (b & d) | (c & d);
      static const uint32_t k[] = {0x5A827999, 0x6ED9EBA1, 0x8F1BBCDC, 0xCA62C1D6};
      const uint32_t t = ROL(a, 5) + f + e + k[i / 20] + w[i];
      e = d, d = c, c = ROL(b, 30), b = a, a = t;
    }
#undef ROL
    h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e;
  }
  free(m);
  for (int i = 0; i < 20; i++) out[i] = (uint8_t)(h[i / 4] >> (24 - i % 4 * 8));
}

static void accept_key(const char *key, char out[29]) {
  static const char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  char text[128];
  uint8_t h[21] = {0};
  snprintf(text, sizeof(text), "%.64s258EAFA5-E914-47DA-95CA-C5AB0DC85B11", key);
  sha1((const uint8_t *)text, strlen(text), h);
  for (int i = 0; i < 7; i++) {
    const uint32_t v = (uint32_t)h[i * 3] << 16 | (uint32_t)h[i * 3 + 1] << 8 | h[i * 3 + 2];
    for (int k = 0; k < 4; k++) out[i * 4 + k] = digits[v >> (18 - 6 * k) & 63];
  }
  out[27] = '=';
  out[28] = 0;
}

/* The program's thread is to look at the event soon. */
static void give(Frontend *of, int what, const char *text, size_t len) {
  Event *e = need(malloc(sizeof(*e) + len + 1));
  e->next = NULL;
  e->of = of;
  e->what = what;
  e->len = len;
  if (len) memcpy(e->text, text, len);
  e->text[len] = 0;
  pthread_mutex_lock(&host.lock);
  *host.last = e;
  host.last = &e->next;
  pthread_cond_broadcast(&host.cond);
  pthread_mutex_unlock(&host.lock);
  JS_RequestDebugInterrupt(host.rt);
}

static void answer(int fd, const char *status, const char *body) {
  char head[256];
  const int n = snprintf(head, sizeof(head),
                         "HTTP/1.0 %s\r\nContent-Type: application/json; charset=UTF-8\r\n"
                         "Cache-Control: no-cache\r\nContent-Length: %zu\r\n\r\n", status, strlen(body));
  if (write_all(fd, head, (size_t)n)) write_all(fd, body, strlen(body));
}

static void send_frame(int fd, int op, const char *text, size_t len) {
  uint8_t head[10] = {(uint8_t)(0x80 | op)};
  size_t n = 2;
  if (len < 126) {
    head[1] = (uint8_t)len;
  } else if (len < 65536) {
    head[1] = 126, head[2] = (uint8_t)(len >> 8), head[3] = (uint8_t)len, n = 4;
  } else {
    head[1] = 127, n = 10;
    for (int i = 0; i < 8; i++) head[2 + i] = (uint8_t)((uint64_t)len >> (56 - 8 * i));
  }
  static pthread_mutex_t one = PTHREAD_MUTEX_INITIALIZER; /* a pong comes from another thread */
  pthread_mutex_lock(&one);
  if (write_all(fd, head, n)) write_all(fd, text, len);
  pthread_mutex_unlock(&one);
}

static void read_messages(Frontend *of) {
  char *text = NULL;
  size_t len = 0;
  for (;;) {
    uint8_t head[2], ext[8], mask[4] = {0};
    if (!read_all(of->fd, head, 2)) break;
    uint64_t n = head[1] & 127;
    if (n >= 126) {
      const int bytes = n == 126 ? 2 : 8;
      if (!read_all(of->fd, ext, (size_t)bytes)) break;
      n = 0;
      for (int i = 0; i < bytes; i++) n = n << 8 | ext[i];
    }
    if (n > 256u << 20 || (head[1] & 128 && !read_all(of->fd, mask, 4))) break;
    char *part = need(malloc((size_t)n + 1));
    if (!read_all(of->fd, part, (size_t)n)) {
      free(part);
      break;
    }
    for (size_t i = 0; i < n; i++) part[i] ^= (char)mask[i % 4];
    const int op = head[0] & 15;
    if (op == 9) send_frame(of->fd, 10, part, (size_t)n);
    if (op <= 2) {
      text = need(realloc(text, len + (size_t)n + 1));
      memcpy(text + len, part, (size_t)n);
      len += (size_t)n;
      if (head[0] & 128) {
        give(of, MESSAGE, text, len);
        len = 0;
      }
    }
    free(part);
    if (op == 8) break;
  }
  free(text);
}

static void *serve(void *arg) {
  const int fd = (int)(intptr_t)arg;
  char head[8192], path[256] = "", body[2048], url[1100], key[80] = "";
  size_t n = 0;
  while (n < sizeof(head) - 1 && !(n >= 4 && !memcmp(head + n - 4, "\r\n\r\n", 4)))
    if (recv(fd, head + n, 1, 0) == 1) n++;
    else break;
  head[n] = 0;
  sscanf(head, "GET %255s", path);
  char *k = strcasestr(head, "\r\nSec-WebSocket-Key:");
  if (k) sscanf(k + 20, " %79s", key);
  snprintf(url, sizeof(url), "file://%s", host.program);
  if (*key && path[0] == '/' && !strcmp(path + 1, host.id)) {
    char accept[29];
    accept_key(key, accept);
    n = (size_t)snprintf(body, sizeof(body),
                         "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                         "Sec-WebSocket-Accept: %s\r\n\r\n", accept);
    if (write_all(fd, body, n)) {
      Frontend *of = need(calloc(1, sizeof(*of)));
      of->fd = fd;
      give(of, CONNECTED, NULL, 0);
      read_messages(of);
      give(of, GONE, NULL, 0); /* that closes the socket */
      return NULL;
    }
  } else if (!strcmp(path, "/json/version")) {
    answer(fd, "200 OK", "{\"Browser\": \"quickjs\", \"Protocol-Version\": \"1.3\"}\n");
  } else if (!strcmp(path, "/json") || !strcmp(path, "/json/list")) {
    snprintf(body, sizeof(body),
             "[{\"description\": \"QuickJS instance\", \"id\": \"%s\", \"title\": \"%.300s\", \"type\": \"node\", \"url\": \"%.300s\",\n"
             "\"devtoolsFrontendUrl\": \"devtools://devtools/bundled/js_app.html?experiments=true&v8only=true&ws=127.0.0.1:%d/%s\",\n"
             "\"webSocketDebuggerUrl\": \"ws://127.0.0.1:%d/%s\"}]\n",
             host.id, host.program, url, host.port, host.id, host.port, host.id);
    answer(fd, "200 OK", body);
  } else {
    answer(fd, "404 Not Found", "");
  }
  close(fd);
  return NULL;
}

static void *listen_for(void *arg) {
  const int at = (int)(intptr_t)arg;
  for (;;) {
    const int fd = accept(at, NULL, NULL);
    int on = 1;
    pthread_t t;
    if (fd < 0) continue;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
    if (pthread_create(&t, NULL, serve, (void *)(intptr_t)fd) != 0) close(fd);
    else pthread_detach(t);
  }
}

static void start_listening(void) {
  struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons((uint16_t)host.port)};
  socklen_t len = sizeof(a);
  const int fd = socket(AF_INET, SOCK_STREAM, 0);
  int on = 1;
  pthread_t t;
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
  if (fd < 0 || bind(fd, (struct sockaddr *)&a, sizeof(a)) || listen(fd, 8) || getsockname(fd, (struct sockaddr *)&a, &len))
    fail(strerror(errno));
  host.port = ntohs(a.sin_port);
  if (pthread_create(&t, NULL, listen_for, (void *)(intptr_t)fd)) fail("no thread");
  fprintf(stderr, "Debugger listening on ws://127.0.0.1:%d/%s\n", host.port, host.id);
}

/* ---- the program's thread ---- */

static void handle_events(void) {
  for (;;) {
    pthread_mutex_lock(&host.lock);
    Event *e = host.first;
    if (e && !(host.first = e->next)) host.last = &host.first;
    pthread_mutex_unlock(&host.lock);
    if (!e) return;
    Frontend *of = e->of;
    if (e->what == CONNECTED) {
      of->session = qjs_cdp_connect(host.agent, 1, of, NULL, true);
      if (of->session && host.waits) qjs_cdp_wait_for(of->session);
    } else if (e->what == MESSAGE && of->session) {
      write_log('>', e->text, e->len);
      qjs_cdp_dispatch(of->session, e->text, e->len);
    } else if (e->what == GONE) {
      if (of->session) qjs_cdp_disconnect(of->session);
      close(of->fd);
      free(of);
    }
    free(e);
  }
}

/* until > 0: at most until then */
static void wait_for_event(double until) {
  pthread_mutex_lock(&host.lock);
  if (!host.first && until > 0) {
    const double ms = until - now();
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    if (ms > 0) {
      const long long ns = t.tv_nsec + (long long)(ms * 1e6);
      t.tv_sec += (time_t)(ns / 1000000000);
      t.tv_nsec = (long)(ns % 1000000000);
      pthread_cond_timedwait(&host.cond, &host.lock, &t);
    }
  } else if (!host.first) {
    pthread_cond_wait(&host.cond, &host.lock);
  }
  pthread_mutex_unlock(&host.lock);
}

static void on_send(void *opaque, void *to, const char *json, size_t len) {
  Frontend *of = to;
  (void)opaque;
  write_log('<', json, len);
  if (of) send_frame(of->fd, 1, json, len);
}

static void on_wait(void *opaque, bool paused) {
  (void)opaque;
  if (!paused) return;
  wait_for_event(0);
  handle_events();
}

static void on_interrupt(void *opaque) { (void)opaque, handle_events(); }
static void on_run(void *opaque, int group) { (void)opaque, (void)group, host.waits = false; }

static double wall_ms(void *opaque) {
  struct timespec t;
  (void)opaque;
  clock_gettime(CLOCK_REALTIME, &t);
  return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
}

static void on_console(void *opaque, JSContext *ctx, const char *type, const char *text, const char *url, int line, int column) {
  (void)opaque, (void)ctx, (void)type, (void)url, (void)line, (void)column;
  printf("%s\n", text);
  fflush(stdout);
}

/* An exception that nothing catches. The program goes on, so that it can be looked at. */
static void report(JSContext *ctx) {
  JSValue e = JS_GetException(ctx);
  const char *text = JS_ToCString(ctx, e);
  fprintf(stderr, "Uncaught %s\n", text ? text : "exception");
  JS_FreeCString(ctx, text);
  if (JS_HasException(ctx)) JS_FreeValue(ctx, JS_GetException(ctx));
  if (!JS_IsUncatchableError(e)) qjs_cdp_exception_thrown(host.agent, ctx, e, false);
  JS_FreeValue(ctx, e);
}

static void on_rejection(JSContext *ctx, JSValueConst promise, JSValueConst reason, bool handled, void *opaque) {
  (void)opaque;
  if (!handled) {
    Rejected *r = need(calloc(1, sizeof(*r)));
    r->promise = JS_DupValue(ctx, promise);
    r->reason = JS_DupValue(ctx, reason);
    Rejected **end = &host.rejected;
    while (*end) end = &(*end)->next;
    *end = r;
    return;
  }
  for (Rejected **at = &host.rejected; *at; at = &(*at)->next) {
    Rejected *r = *at;
    if (!JS_IsStrictEqual(ctx, r->promise, promise)) continue;
    if (r->number) qjs_cdp_exception_revoked(host.agent, ctx, r->number, "Handler added to rejected promise");
    *at = r->next;
    JS_FreeValue(ctx, r->promise);
    JS_FreeValue(ctx, r->reason);
    free(r);
    return;
  }
}

static void run_jobs(void) {
  JSContext *ctx;
  while (JS_ExecutePendingJob(host.rt, &ctx) != 0)
    if (JS_HasException(ctx)) report(ctx);
  for (Rejected *r = host.rejected; r; r = r->next)
    if (!r->number) {
      r->number = qjs_cdp_exception_thrown(host.agent, host.ctx, r->reason, true);
      if (!r->number) r->number = -1;
    }
}

static JSValue set_timer(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int repeats) {
  double ms = 0;
  (void)this_val;
  if (argc < 1 || !JS_IsFunction(ctx, argv[0])) return JS_ThrowTypeError(ctx, "a function is needed");
  if (argc > 1 && JS_ToFloat64(ctx, &ms, argv[1])) return JS_EXCEPTION;
  Timer *t = need(calloc(1, sizeof(*t)));
  if (!(ms >= 1)) ms = 1;
  t->id = ++host.last_timer;
  t->at = now() + ms;
  t->every = repeats ? ms : -1;
  t->func = JS_DupValue(ctx, argv[0]);
  t->next = host.timers;
  host.timers = t;
  qjs_cdp_async_task_scheduled(host.agent, ctx, repeats ? "setInterval" : "setTimeout", (void *)(intptr_t)t->id, repeats);
  return JS_NewInt32(ctx, t->id);
}

static void drop_timer(int id) {
  for (Timer **at = &host.timers; *at; at = &(*at)->next) {
    Timer *t = *at;
    if (t->id != id) continue;
    *at = t->next;
    JS_FreeValue(host.ctx, t->func);
    free(t);
    return;
  }
}

static JSValue clear_timer(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
  int32_t id = 0;
  (void)this_val;
  if (argc > 0 && JS_IsNumber(argv[0]) && JS_ToInt32(ctx, &id, argv[0])) return JS_EXCEPTION;
  qjs_cdp_async_task_canceled(host.agent, (void *)(intptr_t)id);
  drop_timer(id);
  return JS_UNDEFINED;
}

static Timer *next_timer(void) {
  Timer *first = NULL;
  for (Timer *t = host.timers; t; t = t->next)
    if (!first || t->at < first->at || (t->at == first->at && t->id < first->id)) first = t;
  return first;
}

static void run_timer(Timer *t) {
  const int id = t->id;
  JSValue f = JS_DupValue(host.ctx, t->func);
  if (t->every >= 0) t->at = now() + t->every;
  else drop_timer(id);
  qjs_cdp_async_task_started(host.agent, (void *)(intptr_t)id);
  JSValue v = JS_Call(host.ctx, f, JS_UNDEFINED, 0, NULL);
  if (JS_IsException(v)) report(host.ctx);
  JS_FreeValue(host.ctx, v);
  JS_FreeValue(host.ctx, f);
  run_jobs();
  qjs_cdp_async_task_finished(host.agent, (void *)(intptr_t)id);
}

static char *read_file(const char *path, size_t *len) {
  FILE *f = fopen(path, "rb");
  if (!f || fseek(f, 0, SEEK_END)) fail("the program cannot be read");
  *len = (size_t)ftell(f);
  rewind(f);
  char *text = need(malloc(*len + 1));
  if (fread(text, 1, *len, f) != *len) fail("the program cannot be read");
  text[*len] = 0;
  fclose(f);
  return text;
}

/* DevTools asks for the network at its start; there is none here, as in node. */
static char *on_other_method(void *opaque, void *session, const char *method, const char *params) {
  (void)opaque, (void)session, (void)params;
  return strcmp(method, "Network.enable") == 0 ? strdup("{}") : NULL;
}

int main(int argc, char **argv) {
  const char *file = NULL;
  bool brk = false;
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--port") && i + 1 < argc) host.port = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--log") && i + 1 < argc) host.log = need(fopen(argv[++i], "w"));
    else if (!strcmp(argv[i], "--brk")) brk = true;
    else file = argv[i];
  }
  char *full = file ? realpath(file, NULL) : NULL;
  if (!full) fail("usage: devtools-server [--port N] [--brk] [--log FILE] PROGRAM");
  signal(SIGPIPE, SIG_IGN);
  host.program = full;
  host.last = &host.first;
  snprintf(host.id, sizeof(host.id), "%08x-0000-4000-8000-%012llx", (unsigned)getpid(), (unsigned long long)wall_ms(NULL));

  host.rt = need(JS_NewRuntime());
  const QJSCDPClient client = {.send = on_send, .on_interrupt = on_interrupt, .run_if_waiting = on_run, .now_ms = wall_ms,
                               .console_message = on_console, .other_method = on_other_method, .run_jobs = true};
  host.agent = need(qjs_cdp_new_agent(host.rt, &client));
  host.ctx = need(JS_NewContext(host.rt));
  qjs_cdp_set_wait_hook(host.agent, on_wait, NULL);
  JS_SetHostPromiseRejectionTracker(host.rt, on_rejection, NULL);
  const QJSCDPContextInfo info = {.group = 1, .name = "quickjs", .aux_data = "{\"isDefault\":true}"};
  if (!qjs_cdp_context_created(host.agent, host.ctx, &info) || !qjs_cdp_add_console(host.agent, host.ctx)) fail("no agent");
  JSValue global = JS_GetGlobalObject(host.ctx);
  JS_SetPropertyStr(host.ctx, global, "setTimeout", JS_NewCFunctionMagic(host.ctx, set_timer, "setTimeout", 2, JS_CFUNC_generic_magic, 0));
  JS_SetPropertyStr(host.ctx, global, "setInterval", JS_NewCFunctionMagic(host.ctx, set_timer, "setInterval", 2, JS_CFUNC_generic_magic, 1));
  JS_SetPropertyStr(host.ctx, global, "clearTimeout", JS_NewCFunction(host.ctx, clear_timer, "clearTimeout", 1));
  JS_SetPropertyStr(host.ctx, global, "clearInterval", JS_NewCFunction(host.ctx, clear_timer, "clearInterval", 1));
  JS_FreeValue(host.ctx, global);

  host.waits = brk;
  start_listening();
  while (host.waits) {
    wait_for_event(0);
    handle_events();
  }
  size_t len;
  char *text = read_file(full, &len), url[4200];
  const size_t name = strlen(full);
  const bool module = name > 4 && !strcmp(full + name - 4, ".mjs");
  snprintf(url, sizeof(url), "file://%s", full);
  if (brk) qjs_cdp_pause(host.agent);
  JSValue v = JS_Eval(host.ctx, text, len, url, module ? JS_EVAL_TYPE_MODULE : JS_EVAL_TYPE_GLOBAL);
  if (JS_IsException(v)) report(host.ctx);
  JS_FreeValue(host.ctx, v);
  free(text);
  run_jobs();
  for (;;) {
    Timer *t = next_timer();
    handle_events();
    run_jobs();
    t = next_timer();
    if (t && t->at <= now()) run_timer(t);
    else wait_for_event(t ? t->at : 0);
  }
}
