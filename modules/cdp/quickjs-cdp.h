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
 *   handler is installed, so qjs_cdp_new() must be called before any script is
 *   evaluated. A runtime that started without one cannot be attached to later.
 *   The same goes for qjs_cdp_add_context() and the scripts of that context.
 *   The JIT leaves such code to the interpreter. Exceptions are different: the
 *   program stops at them whatever code throws.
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

/* The agent learns of the scripts from the engine, as they are parsed, in place
   of qjs_cdp_script_loaded(). Those of qjs_cdp_new()'s context and of all that
   are added count. `url` may be NULL. It gives the URL that the frontend sees
   for the name of a script, from malloc(), or NULL where that is the name. */
typedef char *QJSCDPUrlFunc(void *opaque, const char *name);
void qjs_cdp_follow_scripts(
    QJSCDPAgent *agent, QJSCDPUrlFunc *url, void *opaque);

/* With qjs_cdp_follow_scripts(): scripts may have come from saved code, which is
   not parsed. The frontend hears of them now, if it wants to. */
void qjs_cdp_scripts_read(QJSCDPAgent *agent);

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
/* The same for a call in `ctx`. */
void qjs_cdp_console_message_in(
    QJSCDPAgent *agent, JSContext *ctx, const char *type, const JSValue *args,
    int count);
/* The same for one `session` that came later. `when`: ms since 1970. */
void qjs_cdp_console_message_again(
    QJSCDPAgent *agent, void *session, JSContext *ctx, const char *type,
    const JSValue *args, int count, double when);

/* Called before and after an evaluation that asks for the command line API. */
typedef void QJSCDPConsoleApiFunc(void *opaque, JSContext *ctx, bool begin);
void qjs_cdp_set_console_api(
    QJSCDPAgent *agent, QJSCDPConsoleApiFunc *fn, void *opaque);
void qjs_cdp_set_async_depth(QJSCDPAgent *agent, int depth);

/* Tells the agent a script was loaded, so it can answer Debugger.scriptParsed
   and resolve breakpoints set against `url`. Call after evaluating each script.
   JS thread only. */
void qjs_cdp_script_loaded(
    QJSCDPAgent *agent, const char *url, const char *source);
/* The same for a script of `ctx`. */
void qjs_cdp_script_loaded_in(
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
   `recurring` stays known until it is canceled. Calls cost nothing while no
   frontend asked for such stacks. JS thread only. */
void qjs_cdp_async_task_scheduled(
    QJSCDPAgent *agent, JSContext *ctx, const char *name, const void *task,
    bool recurring);
void qjs_cdp_async_task_canceled(QJSCDPAgent *agent, const void *task);
void qjs_cdp_async_task_started(QJSCDPAgent *agent, const void *task);
void qjs_cdp_async_task_finished(QJSCDPAgent *agent, const void *task);

/* Asks the running program to stop at the next statement. Any thread. */
void qjs_cdp_pause(QJSCDPAgent *agent);
/* The same with what Debugger.paused gives as its reason. JS thread only. */
void qjs_cdp_pause_for(QJSCDPAgent *agent, const char *reason);
/* Takes back a pause that was asked for and has not come. Any thread. */
void qjs_cdp_cancel_pause(QJSCDPAgent *agent);
/* Stops the running program here and now, inside a function of the embedder's
   that JavaScript called. Nothing happens if the debugger is off. JS thread
   only. */
void qjs_cdp_break(QJSCDPAgent *agent, JSContext *ctx, const char *reason);

/* How many stacks up the frontend wants to see (Debugger.setAsyncCallStackDepth).
   0: none is recorded. */
int qjs_cdp_async_depth(QJSCDPAgent *agent);

#ifdef __cplusplus
}
#endif

#endif /* QUICKJS_CDP_H */
