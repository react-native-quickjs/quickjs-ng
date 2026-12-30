/*
 * Copyright (c) Ammar Ahmed.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 *
 * The Chrome DevTools Protocol, for QuickJS.
 *
 * This is plain C over <quickjs.h> and nothing else. The agent has no runtime
 * and no context of its own: it reads and writes the JSON of the protocol by
 * itself, and runs in the program's contexts only what the frontend asks for.
 *
 * THREADS
 *   Every protocol message is handled on the JS thread. qjs_cdp_send_message()
 *   may be called from any thread; it copies the message and queues it. The
 *   queue is drained by qjs_cdp_poll(), which the embedder calls on the JS
 *   thread, and by the pause loop, which is the only reason the queue exists:
 *   while execution is stopped at a breakpoint the JS thread is inside the
 *   engine, and the frontend still has to be answered.
 *
 * PARSE-TIME INSTRUMENTATION
 *   The engine emits statement traps only into code parsed while a trace
 *   handler is installed, and the JIT leaves such code to the interpreter. By
 *   default qjs_cdp_new() installs one for good, so it must be called before any
 *   script is evaluated, and qjs_cdp_add_context() before those of its context.
 *   With JS_KeepScripts(rt, true) before the first script the agent can be made
 *   at any time, and the program runs compiled code while no session has the
 *   debugger enabled: README.md, "Compiled code until somebody attaches".
 *   Exceptions are different: the program stops at them whatever code throws.
 *
 * CONTEXTS
 *   One agent speaks for all contexts of a runtime that it was given. While it
 *   is paused in one of them, none of them runs. The embedder numbers the
 *   contexts, tells the frontend of them (Runtime.enable and
 *   Runtime.executionContextCreated are its own to answer and send), and
 *   removes a context from the agent before it frees it.
 */

#ifndef QUICKJS_CDP_H
#define QUICKJS_CDP_H

#include <quickjs.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct QJSCDPAgent QJSCDPAgent;

/* Receives one complete CDP message to deliver to the frontend. Called on the
   JS thread. `json` is owned by the agent and is not valid after the call.

   `session` is the token that came with the request being answered, or NULL for
   an event, which belongs to every session at once. A reply must reach only the
   frontend that asked: two frontends can be attached, and answering both makes
   each of them see a response to something it never sent. */
typedef void QJSCDPSendFunc(
    void *opaque, void *session, const char *json, size_t len);

/* Creates the agent and installs the engine's trace handler on `ctx`.
   `execution_context_id` is the id reported in Runtime.executionContextCreated
   and used for everything that names no other context. NULL: there is no
   memory. */
QJSCDPAgent *qjs_cdp_new(
    JSContext *ctx, int execution_context_id, QJSCDPSendFunc *send,
    void *send_opaque);

/* May be called at any time on the JS thread, also by code the agent itself is
   running: inside qjs_cdp_poll, qjs_cdp_console_message, qjs_cdp_script_loaded,
   a pause, or the send and wait functions. From then on the agent calls neither
   send nor wait and does not pause, and a paused program goes on. Its memory
   goes away when the last of those calls has returned. The values it held for
   the frontend go at once. No other thread may use the agent any more. */
void qjs_cdp_free(QJSCDPAgent *agent);

/* Lets the agent speak for another context of the same runtime, or gives one it
   knows another id. False: the context is of another runtime, or there is no
   memory. JS thread only. */
bool qjs_cdp_add_context(QJSCDPAgent *agent, JSContext *ctx, int id);

/* The agent forgets the context and every value it held of it. The agent does
   not keep a context alive, so this comes before JS_FreeContext(). The context
   given to qjs_cdp_new() can be removed too; the next one takes its place. JS
   thread only. */
void qjs_cdp_remove_context(QJSCDPAgent *agent, JSContext *ctx);

/* While the program is paused and no message is queued, the agent calls `wait`
   with true, again and again, instead of sleeping by itself. The call returns
   when a message may be there. With false, once: the program goes on. An
   embedder whose messages arrive through its own event loop runs that loop
   there. JS thread only. */
typedef void QJSCDPWaitFunc(void *opaque, bool paused);
void qjs_cdp_set_wait_hook(
    QJSCDPAgent *agent, QJSCDPWaitFunc *wait, void *opaque);

/* True when this agent implements `method`.
   A request it does not implement must be left to whoever else is listening
   rather than answered with an error: the frontend talks to several agents at
   once, and refusing on behalf of all of them is not ours to do. */
bool qjs_cdp_handles(const char *method);

/* Tells the agent which execution context it is speaking for. The embedder
   assigns the id, and a Runtime.evaluate naming an unknown context is refused
   rather than run in this one. This is the id of the first context;
   qjs_cdp_add_context() changes that of any. */
void qjs_cdp_set_execution_context(QJSCDPAgent *agent, int id);

/* Queues one CDP message from `session`. Any thread. */
void qjs_cdp_send_message(
    QJSCDPAgent *agent, void *session, const char *json, size_t len);

/* Handles every queued message. JS thread only. */
void qjs_cdp_poll(QJSCDPAgent *agent);

/* Reports a console call to the frontend as Runtime.consoleAPICalled. `type` is
   the protocol's name for it ("log", "warning", ...). The values are borrowed
   for the duration of the call. JS thread only. */
void qjs_cdp_console_message(
    QJSCDPAgent *agent, const char *type, const JSValue *args, int count);
/* The same for a call in `ctx`. The agent keeps `type` itself, not a copy: it is never freed. */
void qjs_cdp_console_message_in(
    QJSCDPAgent *agent, JSContext *ctx, const char *type, const JSValue *args,
    int count);

/* What the function `method` of a console does, for a host with a console of its own: also those that count, take times or profiles. */
JSValue qjs_cdp_console_call(JSContext *ctx, const char *method, int argc, JSValueConst *argv);

/* Tells the agent a script was loaded, so it can answer Debugger.scriptParsed
   and resolve breakpoints set against `url`. Call after evaluating each script.
   The answer is the script's number: of a script with this name and text that
   the engine has announced in this context the frontends are not told again, and
   the number is the one they know. 0: the agent does not know the context. JS
   thread only. */
uint32_t qjs_cdp_script_loaded(
    QJSCDPAgent *agent, const char *url, const char *source);
/* The same for a script of `ctx`. */
uint32_t qjs_cdp_script_loaded_in(
    QJSCDPAgent *agent, JSContext *ctx, const char *url, const char *source);

/* Everything a replacement agent needs to carry on where this one left off:
   whether the debugger was enabled, which breakpoints the frontend has set and
   at which exceptions it wants to stop.
   React Native destroys and recreates the runtime on a reload, and the frontend
   is not told -- from its side the breakpoints it set are still set.

   Export returns a string the caller frees with free(); import takes one back. */
char *qjs_cdp_export_state(QJSCDPAgent *agent);
void qjs_cdp_import_state(QJSCDPAgent *agent, const char *json);

/* Whether the debugger is switched on for the runtime.

   Debugger.enable turns it on by itself, so a lone embedder needs none of this.
   Turning it OFF is different: enabling is per session and two frontends can
   disagree, so Debugger.disable from one of them is not the whole story. An
   embedder that supports several sessions calls the setter with the union.
   After an import this is whatever it was before the reload. */
bool qjs_cdp_debugger_enabled(QJSCDPAgent *agent);
void qjs_cdp_set_debugger_enabled(QJSCDPAgent *agent, bool enabled);

/* The call stack right now, as a Runtime.StackTrace JSON object. Returns a
   string the caller frees with free(), or NULL when nothing is running.
   `frames_to_skip` drops that many innermost frames, which is how a native
   function leaves itself out of the trace it is capturing. JS thread only. */
char *qjs_cdp_capture_stack_trace(QJSCDPAgent *agent, int frames_to_skip);

/* What the embedder runs later because the program asked for it, such as a
   timer, so that a pause in it shows where that was (asynchronous stacks). The
   agent follows promises by itself. `task` is any address that stands for the
   task; `name` is what the frontend shows, such as "setTimeout". A task that is
   `recurring` stays known until it is canceled. `ctx` is NULL if no program asked for it. Calls cost nothing while no
   frontend asked for such stacks. JS thread only. */
void qjs_cdp_async_task_scheduled(
    QJSCDPAgent *agent, JSContext *ctx, const char *name, const void *task,
    bool recurring);
void qjs_cdp_async_task_canceled(QJSCDPAgent *agent, const void *task);
void qjs_cdp_async_task_started(QJSCDPAgent *agent, const void *task);
void qjs_cdp_async_task_finished(QJSCDPAgent *agent, const void *task);

/* Asks the running program to stop at the next statement. Any thread. */
void qjs_cdp_pause(QJSCDPAgent *agent);

/* ---- sessions ----
 *
 * The interface above is one session that all frontends share. The one below
 * gives each frontend a session of its own, with its breakpoints, its objects
 * and its settings, as DevTools expects of a page, a worker or a program such
 * as Node. Contexts belong to groups (a page and its frames are one), and a
 * session speaks for one group. The agent answers every method of the domains
 * Runtime, Console, Debugger, Profiler, HeapProfiler and Schema.
 *
 * All of it is for the JS thread, except qjs_cdp_send_message(), which takes a
 * session as its second argument here.
 */
typedef struct QJSCDPSession QJSCDPSession;

/* What the embedder does for the agent. Everything but `send` may be NULL.
   Texts that come back are taken with free(). */
typedef struct QJSCDPClient {
  void *opaque;
  /* `session` is the handle given to qjs_cdp_connect(). */
  QJSCDPSendFunc *send;
  /* Not 0: the number the agent gives itself, else it counts. */
  long long isolate_id;
  /* The context for requests that name none. NULL: the group's first. */
  JSContext *(*default_context)(void *opaque, int group);
  /* A subtype the embedder has for an object of its own, such as "node", or
     NULL. It may set a description. */
  const char *(*subtype)(void *opaque, JSContext *ctx, JSValueConst v, char **description);
  /* May Runtime.queryObjects show the object? */
  bool (*inspectable)(void *opaque, JSContext *ctx, JSValueConst v);
  /* What is known of an exception beside it, as a JSON object. */
  char *(*exception_data)(void *opaque, JSContext *ctx, JSValueConst exception);
  /* Jobs that wait are run after the code of a request, by the agent. */
  bool run_jobs;
  /* The time of messages, in milliseconds since 1970. */
  double (*now_ms)(void *opaque);
  /* console.memory. It only reports: an evaluation without side effects may ask too. */
  JSValue (*memory_info)(void *opaque, JSContext *ctx);
  /* Each console call, also without a frontend. */
  void (*console_message)(void *opaque, JSContext *ctx, const char *type, const char *text,
                          const char *url, int line, int column);
  /* Adds functions of its own to those of the console's command line. */
  void (*command_line_api)(void *opaque, JSContext *ctx, JSValueConst object);
  /* Runtime.runIfWaitingForDebugger */
  void (*run_if_waiting)(void *opaque, int group);
  /* The URL a script gets for the name it was given, or NULL. */
  char *(*script_url)(void *opaque, const char *name);
  void (*async_depth_changed)(void *opaque, int depth);
  /* Runs soon after JS_RequestDebugInterrupt(), inside of the running program.
     It may dispatch messages. */
  void (*on_interrupt)(void *opaque);
  /* A method that the agent does not have, such as Network.enable. `params` is
     a JSON object, or NULL. Returns the result, a JSON object from malloc(), or
     NULL: the method is refused as unknown. */
  char *(*other_method)(void *opaque, void *session, const char *method, const char *params);
  /* The text of an exception that nothing caught has its message too, as V8's
     own shell sends it. Browsers and node send "Uncaught" and the exception
     beside it, and frontends put the two together. */
  bool message_in_text;
  /* For a runtime that does not keep its scripts. True: code gets places to
     stop at only from the first session on that enables the debugger or asks
     for coverage, and not from the start; until then it is compiled as if there
     were no agent. The debugger can not stop in what was compiled before. */
  bool stops_on_demand;
} QJSCDPClient;

/* To be called before anything is compiled, as qjs_cdp_new(), if the runtime
   does not keep its scripts (JS_KeepScripts). One agent for a runtime. */
QJSCDPAgent *qjs_cdp_new_agent(JSRuntime *rt, const QJSCDPClient *client);

typedef struct QJSCDPContextInfo {
  int id; /* 0: the agent numbers it */
  int group;
  const char *name, *origin;
  const char *aux_data; /* a JSON object, or NULL */
} QJSCDPContextInfo;
/* Returns the context's id, or 0. The end is qjs_cdp_remove_context(). */
int qjs_cdp_context_created(QJSCDPAgent *agent, JSContext *ctx, const QJSCDPContextInfo *info);
/* A context can go in a collection of garbage, without qjs_cdp_remove_context(): the agent notices, and tells the sessions of it here. To be
   called when code may run again. */
void qjs_cdp_contexts_collected(QJSCDPAgent *agent);
/* The debugger can stop in what is compiled from now on, for a client with `stops_on_demand`. */
void qjs_cdp_make_stops(QJSCDPAgent *agent);
/* The page goes: all contexts and scripts of the group are forgotten. */
void qjs_cdp_reset_group(QJSCDPAgent *agent, int group);

/* `state` is what qjs_cdp_session_state() returned for a session before it, or
   NULL. A frontend that is not `trusted` gets what a page may see of itself:
   no profiles, and nothing of other isolates. */
QJSCDPSession *qjs_cdp_connect(
    QJSCDPAgent *agent, int group, void *handle, const char *state, bool trusted);
/* The program waits for this session too: run_if_waiting is called once all such sessions of the group have sent
   Runtime.runIfWaitingForDebugger, or are gone. */
void qjs_cdp_wait_for(QJSCDPSession *session);
char *qjs_cdp_session_state(QJSCDPSession *session);
void qjs_cdp_disconnect(QJSCDPSession *session);
/* Ends its debugging; it cannot be enabled again. */
void qjs_cdp_stop(QJSCDPSession *session);
/* Handles one message at once. */
void qjs_cdp_dispatch(QJSCDPSession *session, const char *json, size_t len);

/* Defines `console` in the context, for programs whose embedder has none. */
bool qjs_cdp_add_console(QJSCDPAgent *agent, JSContext *ctx);
/* The value becomes $0 of the console. */
void qjs_cdp_add_inspected(QJSCDPSession *session, JSContext *ctx, JSValueConst v);

/* Reports an exception that nothing caught, or that a promise was rejected with
   and nobody handled. Returns its number, for qjs_cdp_exception_revoked() when
   somebody handles it later. */
int qjs_cdp_exception_thrown(
    QJSCDPAgent *agent, JSContext *ctx, JSValueConst exception, bool in_promise);
void qjs_cdp_exception_revoked(
    QJSCDPAgent *agent, JSContext *ctx, int id, const char *reason);

/* The url that the frontends know the script by which has this number (JSDebugFrameInfo.script_id), or NULL. It lasts until the next call.
   JS thread only. */
const char *qjs_cdp_script_url(QJSCDPAgent *agent, uint32_t id);

/* The program stops at the next statement, or now, for a reason of the
   embedder's. `details` is a JSON object, or NULL. */
void qjs_cdp_schedule_pause(QJSCDPSession *session, const char *reason, const char *details);
void qjs_cdp_cancel_pause(QJSCDPSession *session);
void qjs_cdp_break_program(
    QJSCDPSession *session, JSContext *ctx, const char *reason, const char *details);
bool qjs_cdp_is_paused(QJSCDPAgent *agent);
void qjs_cdp_set_skip_pauses(QJSCDPSession *session, bool skip);

/* A stack that a task in another runtime goes back to, such as the one of a
   postMessage(). `id` 0: nobody asked for such stacks. */
typedef struct QJSCDPStackId {
  uint32_t id;
  char debugger[48];
  bool should_pause; /* somebody stepped into it */
} QJSCDPStackId;
QJSCDPStackId qjs_cdp_store_stack(QJSCDPAgent *agent, JSContext *ctx, const char *what);
void qjs_cdp_external_task_started(QJSCDPAgent *agent, const QJSCDPStackId *id);
void qjs_cdp_external_task_finished(QJSCDPAgent *agent, const QJSCDPStackId *id);

/* A breakpoint that the session has from its start, for scripts to come. `type`:
   1 the script's URL, 2 a pattern for it, 3 the hash of its text. */
void qjs_cdp_add_url_breakpoint(
    QJSCDPSession *session, const char *id, int type, const char *selector,
    int line, int column, const char *condition);

/* The stacks of asynchronous starts that are kept, at most 8192. If there are
   more, the older half goes. For tests, as is the count. */
void qjs_cdp_set_max_async_stacks(QJSCDPAgent *agent, int max);
void qjs_cdp_count_async_stacks(const QJSCDPAgent *agent, int *stacks, int *tasks, int *recurring);

#ifdef __cplusplus
}
#endif

#endif /* QUICKJS_CDP_H */
