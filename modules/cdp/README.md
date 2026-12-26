# The Chrome DevTools Protocol, for QuickJS

Two files. `quickjs-cdp.h` is the API, `quickjs-cdp.c` is the whole
implementation, in C over `<quickjs.h>` and nothing else.

## What the protocol is

Chrome DevTools debugs a JavaScript engine over a WebSocket, in JSON. Requests
carry an `id` and get a reply with the same `id`; the engine also volunteers
events, which have no `id`:

```
->  {"id":7,"method":"Debugger.setBreakpointByUrl","params":{"url":"app.js","lineNumber":12}}
<-  {"id":7,"result":{"breakpointId":"1","locations":[...]}}
<-  {"method":"Debugger.paused","params":{"callFrames":[...],"reason":"other"}}
```

That is the whole of it. Methods are grouped into domains — `Runtime` for
evaluating expressions and inspecting values, `Debugger` for breakpoints,
stepping and stack frames — and the domain is part of the method name.
Everything below is in service of those three lines.

## What keeps it small and out of the way

A message is read into a small tree of C structs (`Json`), and a reply is such a
tree, written out as text. That is about 400 lines, and there is no generated
marshalling code.

The agent has no JavaScript runtime or context of its own. Answering a message
does not allocate in, collect from or throw into the program's heap, except where
the frontend asks for that: to evaluate something, to call a function, to look
into an object.

## Contexts

One agent speaks for all contexts of a runtime that it was given:

```c
QJSCDPAgent *agent = qjs_cdp_new(first, 1, send_to_frontend, socket);
qjs_cdp_add_context(agent, second, 2);
...
qjs_cdp_remove_context(agent, second);  /* before JS_FreeContext(second) */
```

A request names a context by `contextId` or `executionContextId`; without one it
means the first. An unknown one is refused. An object the frontend holds is used
in the context it was given out in, and a paused frame in the context of its
function. The embedder announces the contexts itself (`Runtime.enable`,
`Runtime.executionContextCreated`).

## How pausing works

This is the only genuinely delicate part.

The engine emits a trap at every statement boundary and calls `on_statement`.
Almost always the answer is "keep going" and the function returns immediately.
When it decides to stop — a breakpoint matched, a step finished, the frontend
asked — it does **not** return. It calls `pause_until_resumed`, which sends
`Debugger.paused` and then loops, handling protocol messages, until something
tells it to continue.

So while execution is stopped the JS thread is *inside the engine*, half way
down `JS_Eval`. It cannot go back to whatever normally pumps the message queue,
which is exactly why the queue exists:

```
any thread                  JS thread
----------                  ---------
qjs_cdp_send_message  --->  queue  ---> pause_until_resumed drains it
                                        (or qjs_cdp_poll, when not paused)
```

An embedder that has other things to do in the meantime, or that reads its socket
on the same thread, gives the agent a function to call in place of sleeping:
`qjs_cdp_set_wait_hook`.

`Debugger.resume` and the three step methods set a flag and signal a condition
variable; the loop notices, returns, and the engine carries on from the
statement it stopped at. Stepping is then a comparison against the stack depth
recorded when the loop exited:

| mode | stops at the next statement where |
|---|---|
| `MODE_STEP_INTO` | anywhere |
| `MODE_STEP_OVER` | depth is no deeper than where we resumed |
| `MODE_STEP_OUT` | depth is shallower than where we resumed |

## Instrumentation is decided before anything runs

The engine emits those statement traps at **parse time**, and only into code
compiled while a trace handler was installed. `qjs_cdp_new` installs one, so it
has to be called before any script is evaluated. A runtime that started without
one cannot be attached to later — there are no traps in its bytecode to attach
to.

`Debugger.disable` therefore *disarms* the handler rather than removing it.
Removing it would permanently un-instrument everything parsed afterwards.

The JIT compiles no code that has traps, and such code is not taken from an
image made ahead of time either. All other code is compiled as always. In a frame
of compiled code a variable that the code no longer keeps shows as `undefined`,
and the frame's own variables cannot be set.

## Pausing on exceptions

`Debugger.setPauseOnExceptions` takes `none`, `caught`, `uncaught` and `all`. The
engine calls `on_exception` where an exception starts, before any frame is left,
for all code, with traps or without. An exception counts as caught when a `catch`
of the functions that are running will get it. An async function ends the search:
what leaves it goes into its promise.

Each exception is reported once; `throw e` in a `catch` is a new one.

## What is in the file

| | |
|---|---|
| JSON | `json_parse`, `json_print`, `json_object`, `json_set_string`, `json_get_int`, … |
| Sending | `send_result`, `send_error`, `send_event` |
| Contexts | the contexts the agent speaks for, and their ids |
| Remote objects | the `objectId` ↔ live `JSValue` table the frontend holds references through |
| `to_remote_object` | a `JSValue` as the frontend wants to see it: type, class, description |
| Scripts and breakpoints | plain arrays; a breakpoint URL matches any script URL ending with it |
| `call_frames` | the stack, from `JS_GetFrameInfoAtLevel` and `JS_GetLocalVariablesAtLevel` |
| Pausing | `on_statement`, `on_exception`, `pause_until_resumed`, `resume_with` |
| `dispatch` | one `else if` per method. No tables, no registration |

The protocol counts lines and columns from zero and the engine counts from one,
so every conversion is explicit at the point it happens. Getting it wrong shows
up as "breakpoints are off by one", never as a crash.

## Editing a variable in a paused frame

`Debugger.setVariableValue` writes a local in a frame that is stopped, and the
program then uses the new value. This is
`JS_SetVariableAtLevel`, so the frontend's "edit value" reaches the live frame rather than a copy of it:

```
paused in add(2, 3), set y = 40, resume  ->  result is 42
```

## Testing

`test/cdp_test.cpp` is the fast gate: it asserts on the JSON text, because that
text is the contract and a test that reached inside the agent could pass while
the wire format was wrong.

The real measure is somebody else's suite. In react-native-quickjs,
`modules/cdp/test/rn-inspector/` builds React Native's own `JsiIntegrationTest.cpp` out of `node_modules`, unmodified, and
points its engine list at this one; `generate-suite.mjs` redirects the three
lines that name an engine adapter and changes nothing else. A failing-test list
from a suite we did not write is a work plan in a way our own assertions are
not.

Measured 2026-09-01, macOS arm64: **26 pass, 1 fail, 0 crash of 27.**

The one failure is `testCaptureAndSerializeStackTrace`, and only its column
numbers: we report the first character of the callee where the suite expects the
opening paren. Frame count, function names, script ids and line numbers all
match. The engine records a frame's column from the pc2line table at the call
instruction, so closing this means changing what the engine records, not what
this layer reports.

## What it does not do

| | |
|---|---|
| `Debugger.setBlackboxPatterns`, `setBlackboxedRanges`, `setAsyncCallStackDepth` | refused, unless they switch it off |
| `this` of a call frame | always `undefined` |
| `awaitPromise` | a promise that is settled is answered with its result; one that is not is refused. `Runtime.evaluate` ignores it |
| exceptions that native code swallows | reported as uncaught, for example one thrown in the function given to `new Promise` |
| `Debugger.setBreakpoint`, `continueToLocation`, `getPossibleBreakpoints` | not implemented. Breakpoints are set by URL only |
| `Runtime.compileScript`, `globalLexicalScopeNames`, `terminateExecution` | not implemented |
| `Profiler`, `HeapProfiler` | not implemented |
| `Debugger.setScriptSource`, `restartFrame`, `setReturnValue` | not possible: the engine cannot rewrite or unwind a live frame |

## Using it


```c
QJSCDPAgent *agent = qjs_cdp_new(ctx, 1, send_to_frontend, socket);

qjs_cdp_send_message(agent, session, text, len);  /* any thread */
qjs_cdp_poll(agent);                      /* JS thread */

qjs_cdp_script_loaded(agent, url, source);  /* after evaluating each script */
```
