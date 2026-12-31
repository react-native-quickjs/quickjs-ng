---
outline: [2, 3]
---

# Chrome DevTools Protocol (`modules/cdp`)

`modules/cdp` is a self-contained Chrome DevTools Protocol (CDP) agent written in plain C over `quickjs.h`. It lets you attach Chrome DevTools (or any CDP-compatible debugger) to inspect variables, set breakpoints, step through JavaScript and WebAssembly, record CPU/heap profiles, and inspect heap snapshots—without spinning up an auxiliary JavaScript runtime.

<CdpLateAttachDiagram />

## Design highlights

- **Tiny and self-contained:** Built on a ~400-line internal JSON parser/serializer in C (`quickjs-cdp.h` + `quickjs-cdp.c` and its `.inc` domain modules) with zero generated bindings and zero third-party dependencies.
- **Doesn't pollute your app heap:** Answering protocol messages never allocates inside, triggers GC on, or throws into your application's [`JSRuntime`](../api/runtime#JSRuntime), except when the frontend explicitly evaluates an expression, calls a function, or inspects an object.
- **Supported CDP domains:** `Runtime`, `Debugger`, `Console`, `Profiler`, `HeapProfiler`, and `Schema`. Any other domain (such as `Network` or `Page`) can be handled cleanly by your host via `QJSCDPClient.other_method`.
- **Live variable editing:** `Debugger.setVariableValue` mutates the real live local variable in a paused stack frame via [`JS_SetVariableAtLevel`](../api/debug-stack#JS_SetVariableAtLevel) so resuming executes with the edited value.
- **WebAssembly debugging:** When the debugger is active, WebAssembly modules transition to the interpreter ([`JS_SetDebugWasm`](../api/debug-scripts#JS_SetDebugWasm)) so you can step through Wasm instructions and inspect frames, returning to compiled native code once debugging finishes.

## Enabling and linking

```bash
cmake -B build -DQJS_BUILD_CDP=ON
cmake --build build
```

Link your application against `qjs_cdp` and `#include "quickjs-cdp.h"`. The engine needs its debugger hooks, which are there by default.

With `-DQJS_CDP_WASM_TEXT=OFF` the debugger shows WebAssembly modules without their text, which saves 40 to 70 KB.

## Two ways to integrate

| | Simple API | Session API |
|---|---|---|
| Frontends | One, or several that share everything | Each has its own breakpoints and settings |
| Create with | `qjs_cdp_new()` | `qjs_cdp_new_agent()` and `qjs_cdp_connect()` |
| `console` object | Yours | Yours, or `qjs_cdp_add_console()` |

`quickjs-cdp.h` offers a **simple API** for single-session embedders and a **full session/client API** for browsers, multi-frontend servers, and runtimes like Node or React Native.

### 1. Simple single-session API

Use this when one WebSocket connection attaches to a runtime:

```c
#include "quickjs.h"
#include "quickjs-cdp.h"

static void send_to_frontend(void *opaque, void *session,
                             const char *json, size_t len) {
    ws_send(opaque, session, json, len);
}

/* Setup on the JS thread */
JSRuntime *rt = JS_NewRuntime();
JS_KeepScripts(rt, true);   /* optional: run JIT at full speed until attached */
JSContext *ctx = JS_NewContext(rt);

QJSCDPAgent *agent = qjs_cdp_new(ctx, /*execution_context_id=*/1,
                                 send_to_frontend, my_socket);

/* From your network / WebSocket thread when JSON arrives: */
qjs_cdp_send_message(agent, session_token, msg, msg_len);

/* On the JS thread between event-loop turns: */
qjs_cdp_poll(agent);

/* After evaluating a script: */
qjs_cdp_script_loaded(agent, "app.js", source_text);

/* Tear down safely on the JS thread: */
qjs_cdp_free(agent);
```

- **Multiple contexts:** One agent can serve multiple [`JSContext`](../api/context#JSContext)s in the same runtime via `qjs_cdp_add_context(agent, ctx2, 2)` and `qjs_cdp_remove_context(agent, ctx2)` (always remove before [`JS_FreeContext`](../api/context#JS_FreeContext)).
- **Custom wait hook while paused:** When paused at a breakpoint, the JS thread stays inside [`JS_Eval`](../api/eval#JS_Eval) draining the message queue inside `pause_until_resumed`. If your host pumps sockets or UI events on the same thread, register `qjs_cdp_set_wait_hook(agent, wait_fn, opaque)` so the pause loop yields to your loop instead of sleeping on a condition variable.
- **Preserving breakpoints across hot reloads:** Use `qjs_cdp_export_state(agent)` before destroying a runtime and `qjs_cdp_import_state(new_agent, saved)` after recreating it so the frontend's breakpoints, enabled state, and exception pause settings are kept.
- **Console & async stacks:** Forward `console.*` calls with `qjs_cdp_console_message()`, and report timers/host callbacks with `qjs_cdp_async_task_scheduled`, `qjs_cdp_async_task_started`, `qjs_cdp_async_task_finished`, and `qjs_cdp_async_task_canceled` (promises are tracked automatically; up to 8,192 async stacks are kept).

### 2. Full multi-session client API (`qjs_cdp_new_agent`)

When multiple DevTools clients can connect independently—each with its own breakpoints, remote object table, console `$0` history, and context group—use `qjs_cdp_new_agent(rt, &client)`:

```c
static char *handle_other_method(void *opaque, void *session,
                                 const char *method, const char *params) {
    if (strcmp(method, "Network.enable") == 0)
        return strdup("{}");
    return NULL; /* unknown method */
}

QJSCDPClient client = {
    .opaque = my_app,
    .send = send_to_frontend,
    .run_jobs = true,
    .other_method = handle_other_method,
};

QJSCDPAgent *agent = qjs_cdp_new_agent(rt, &client);

QJSCDPContextInfo info = { .id = 1, .group = 1, .name = "main", .origin = "app://" };
qjs_cdp_context_created(agent, ctx, &info);
qjs_cdp_add_console(agent, ctx); /* optional built-in console object */

/* Per DevTools client connection: */
QJSCDPSession *sess = qjs_cdp_connect(agent, /*group=*/1, client_handle,
                                      /*saved_state=*/NULL, /*trusted=*/true);
qjs_cdp_dispatch(sess, json, len);
/* ... */
qjs_cdp_disconnect(sess);
```

Additional capabilities in the session API:

- **`qjs_cdp_wait_for(session)`** — pause startup until all waiting sessions send `Runtime.runIfWaitingForDebugger` (triggers `client.run_if_waiting`).
- **`qjs_cdp_exception_thrown` / `qjs_cdp_exception_revoked`** — report uncaught exceptions and unhandled promise rejections to DevTools.
- **`qjs_cdp_schedule_pause` / `qjs_cdp_break_program`** — pause execution with a custom host reason and JSON payload.
- **`qjs_cdp_store_stack` / `qjs_cdp_external_task_started` / `qjs_cdp_external_task_finished`** — link async stack traces across separate [`JSRuntime`](../api/runtime#JSRuntime)s (such as Web Worker `postMessage`).
- **`qjs_cdp_add_url_breakpoint`** — pre-install breakpoints by URL, regex pattern, or source hash before scripts load.

## C API (`quickjs-cdp.h`)

All functions belong to the thread that runs JavaScript, with two exceptions: `qjs_cdp_send_message()` and `qjs_cdp_pause()` can be called from any thread.

Functions that return a `char *` give you the text. Free it with `free()`.

### Agent and messages

#### `qjs_cdp_new(ctx, id, send, opaque)`
Creates an agent for a single session. `id` is the number of the context that the frontend sees. Returns `NULL` if there is not enough memory.

#### `qjs_cdp_new_agent(rt, client)`
Creates an agent for several sessions, see [`QJSCDPClient`](#qjscdpclient). Call it before you evaluate any script, unless the runtime keeps its scripts with [`JS_KeepScripts()`](../api/debug-scripts#JS_KeepScripts).

#### `qjs_cdp_free(agent)`
Frees the agent. A paused program goes on. After this call, no other thread may use the agent.

#### `QJSCDPSendFunc(opaque, session, json, len)`
Your function that sends a message to the frontend. `session` tells you who asked. For an event of the simple API it is `NULL`: send it to all frontends. `json` is valid only during the call.

#### `qjs_cdp_send_message(agent, session, json, len)`
Puts a message from the frontend into the queue. Any thread. `session` is a value of your own in the simple API, and the `QJSCDPSession *` in the session API.

#### `qjs_cdp_poll(agent)`
Handles all messages in the queue.

#### `qjs_cdp_handles(method)`
Returns whether the agent knows a method, such as `"Debugger.enable"`. Use it when other parts of your program answer messages too.

#### `qjs_cdp_set_wait_hook(agent, wait, opaque)`
Sets a function that waits for messages while the program is paused. It is called with `true` again and again, and once with `false` when the program goes on.

### Contexts

#### `qjs_cdp_add_context(agent, ctx, id)`
Adds another context of the same runtime, or gives a known one a new number. Returns `false` for a context of another runtime.

#### `qjs_cdp_context_created(agent, ctx, info)`
The same for the session API, with a group, a name and an origin. Returns the number of the context, or `0`.

#### `qjs_cdp_remove_context(agent, ctx)`
Forgets a context. Call it before [`JS_FreeContext()`](../api/context#JS_FreeContext).

#### `qjs_cdp_set_execution_context(agent, id)`
Changes the number of the first context.

#### `qjs_cdp_reset_group(agent, group)`
Forgets all contexts and scripts of a group, as when a page is closed.

### Scripts

#### `qjs_cdp_script_loaded(agent, url, source)` / `qjs_cdp_script_loaded_in(agent, ctx, url, source)`
Tell the agent about a script after you evaluated it. Return its number, or `0` for an unknown context.

#### `qjs_cdp_script_url(agent, id)`
Returns the URL of a script by its number, or `NULL`. Valid until the next call.

### Console and exceptions

#### `qjs_cdp_console_message(agent, type, args, count)` / `qjs_cdp_console_message_in(agent, ctx, ...)`
Show a console call in the frontend. `type` is the name in the protocol, such as `"log"` or `"warning"`.

#### `qjs_cdp_add_console(agent, ctx)`
Defines a complete `console` object in a context that has none.

#### `qjs_cdp_exception_thrown(agent, ctx, exception, in_promise)`
Reports an exception that nobody caught. Returns its number.

#### `qjs_cdp_exception_revoked(agent, ctx, id, reason)`
Takes the report back, when a rejected promise is handled later.

#### `qjs_cdp_capture_stack_trace(agent, frames_to_skip)`
Returns the current call stack as JSON, or `NULL` when nothing runs.

### Pausing

#### `qjs_cdp_pause(agent)`
Stops the program at the next statement. Any thread.

#### `qjs_cdp_is_paused(agent)`
Returns whether the program is paused.

#### `qjs_cdp_schedule_pause(session, reason, details)` / `qjs_cdp_cancel_pause(session)`
Ask for a pause at the next statement with a reason of your own, or take the request back. `details` is a JSON object or `NULL`.

#### `qjs_cdp_break_program(session, ctx, reason, details)`
Pauses now.

#### `qjs_cdp_set_skip_pauses(session, skip)`
With `true`, the session ignores all pauses.

#### `qjs_cdp_debugger_enabled(agent)` / `qjs_cdp_set_debugger_enabled(agent, enabled)`
Read or set whether the debugger is on in the simple API. `Debugger.enable` turns it on by itself. If you share one agent between several frontends, turn it off when the last one has disabled it.

#### `qjs_cdp_add_url_breakpoint(session, id, type, selector, line, column, condition)`
Sets a breakpoint for scripts that are loaded later. `type` says what `selector` is: `1` a URL, `2` a pattern for the URL, `3` the hash of the text.

### Sessions

#### `qjs_cdp_connect(agent, group, handle, state, trusted)`
Starts a session for a group of contexts. `handle` is passed to `send`. `state` comes from `qjs_cdp_session_state()` of an earlier session, or is `NULL`. A session that is not `trusted` gets no profiles.

#### `qjs_cdp_dispatch(session, json, len)`
Handles one message at once, without the queue.

#### `qjs_cdp_wait_for(session)`
Lets the start of the program wait for this session. `run_if_waiting` of the client is called when all of them are ready.

#### `qjs_cdp_session_state(session)`
Returns the breakpoints and settings of a session as text.

#### `qjs_cdp_add_inspected(session, ctx, value)`
Makes a value available as `$0` in the console.

#### `qjs_cdp_stop(session)`
Ends debugging in this session for good.

#### `qjs_cdp_disconnect(session)`
Ends the session.

### Keeping state across a reload

#### `qjs_cdp_export_state(agent)` / `qjs_cdp_import_state(agent, json)`
Save the breakpoints and settings of the simple API and give them to a new agent.

### Asynchronous stacks

`task` is any address that stands for the task, for example the one of your timer.

#### `qjs_cdp_async_task_scheduled(agent, ctx, name, task, recurring)`
Call it when the program asks for something that runs later. `name` is shown in the frontend, such as `"setTimeout"`. Pass `true` for `recurring` if the task runs more than once.

#### `qjs_cdp_async_task_started(agent, task)` / `qjs_cdp_async_task_finished(agent, task)`
Call them before and after the task runs.

#### `qjs_cdp_async_task_canceled(agent, task)`
Call it when a task will not run any more.

#### `qjs_cdp_store_stack(agent, ctx, what)`
Returns a `QJSCDPStackId` for a task that goes on in another runtime, such as a message to a worker.

#### `qjs_cdp_external_task_started(agent, id)` / `qjs_cdp_external_task_finished(agent, id)`
Call them in the other runtime before and after that task.

### `QJSCDPClient`

What your program does for the agent of the session API. Only `send` is required. Texts you return must come from `malloc()`; the agent frees them.

| Field | Description |
|---|---|
| `opaque` | Passed to all functions |
| `send` | Sends a message to a frontend |
| `isolate_id` | A number for this runtime. `0`: the agent chooses one |
| `default_context` | The context for requests that name none. Default: the first of the group |
| `run_jobs` | `true`: the agent runs promise jobs after it ran code for a request |
| `other_method` | Answers methods the agent does not know. Returns a JSON object, or `NULL` to refuse |
| `run_if_waiting` | Called when all waiting sessions are ready |
| `on_interrupt` | Runs inside the program soon after [`JS_RequestDebugInterrupt()`](../api/debug-hooks#JS_RequestDebugInterrupt). It may handle messages |
| `script_url` | Gives a script another URL, or returns `NULL` |
| `console_message` | Called for each console call, also without a frontend |
| `command_line_api` | Adds functions to the command line of the console |
| `memory_info` | The value of `console.memory` |
| `now_ms` | The time in milliseconds since 1970 |
| `subtype` | Names a kind of your own objects, such as `"node"`, or returns `NULL` |
| `inspectable` | Whether `Runtime.queryObjects` may show an object |
| `exception_data` | More about an exception, as a JSON object |
| `async_depth_changed` | Called when a frontend asks for another depth of asynchronous stacks |
| `message_in_text` | `true`: the text of an uncaught exception contains its message |

## Full speed until a debugger attaches (`JS_KeepScripts`)

Normally, TurboJS emits statement-boundary debug traps at **parse time**, and the JIT does not compile functions that contain traps. Calling `qjs_cdp_new` directly installs a trace handler immediately, which keeps all subsequently parsed scripts in the interpreter.

To run at **full JIT / AOT speed** until a debugger actually connects, call [`JS_KeepScripts(rt, true)`](../api/debug-scripts#JS_KeepScripts) before loading your first script:

- TurboJS retains each script's source (sharing storage with `Function.prototype.toString`) while running compiled code at full speed.
- When a session enables `Debugger` and sets a breakpoint or requests a pause/step, TurboJS recompiles affected scripts with statement traps ([`JS_AddDebugStops`](../api/debug-scripts#JS_AddDebugStops)) and swaps function bytecode in place while preserving existing closures.
- When the last debugging session disconnects or disables `Debugger`, [`JS_DropDebugStops`](../api/debug-scripts#JS_DropDebugStops) restores trap-free bytecode and the JIT resumes compiling hot functions.

### Known late-attach behaviors

| Scenario for a script loaded before attach | Behavior |
|---|---|
| `scriptParsed`, sources, breakpoints, stepping, `Debugger.pause` | Fully supported |
| Methods, accessors, private methods, class field initializers | Pause normally |
| Exceptions (`setPauseOnExceptions`) and `debugger` statements | Always pause—even in compiled code without traps |
| Already-running loop (including top-level loop) when first pause is requested | Continues in existing frame until exit; functions it calls *will* pause (known limit: no on-stack replacement into trap-instrumented registers) |
| Suspended `async` function or generator | Resumes with old bytecode; pauses on next invocation |
| Scripts loaded from stripped/raw bytecode | Listed without source; cannot set statement breakpoints |
| Live local variables in JIT frames | Variables already dead/optimized out show as `undefined` and cannot be edited |

## Local DevTools testing

With `-DQJS_BUILD_CDP=ON -DQJS_BUILD_MODULE_TESTS=ON`, CMake builds `cdp-test`, `inspector-test`, and (on Unix) `devtools-server` (a local `127.0.0.1` server compatible with Chrome DevTools, similar to `node --inspect`):

```bash
cmake -B build -DQJS_BUILD_CDP=ON -DQJS_BUILD_MODULE_TESTS=ON
cmake --build build
ctest --test-dir build -R cdp
```
