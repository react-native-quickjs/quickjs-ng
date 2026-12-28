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

## Compiled code until somebody attaches

The engine emits those statement traps at **parse time**, and only into code
compiled while a trace handler was installed. By default `qjs_cdp_new` installs
one for good: an agent made before the first script finds traps everywhere, and
the JIT compiles nothing.

A program can also run as fast as it does without a debugger until somebody
attaches one. That takes an option of the runtime, set before the first script:

```c
JS_KeepScripts(rt, true);
```

The runtime then remembers each script with its place and its text, which it
shares with `Function.prototype.toString`. The agent can be made at the start or
at any later time. It installs the handler while a session has the debugger
enabled or takes coverage, and tells its frontends of the older scripts as if it
had seen them. When the first breakpoint is set in one, or a pause or a step is
asked for, the script is compiled once more, and its functions get the new code.
What they captured stays. When the last such session goes, or turns the debugger
off, the functions get code without traps the same way, and the JIT compiles
them again.

| of a script that is older than the session | |
|---|---|
| `scriptParsed`, sources, breakpoints, stepping, `Debugger.pause` | work |
| methods, accessors, private methods, field initializers, functions made later | stop like all others |
| an async function or a generator that waits | goes on with the old code, and stops in the next call |
| a function that is running, also in a loop | goes on with the old code, and stops in a call made after its last frame is gone; not at the next turn of the loop |
| a loop that runs when the first stop is asked for, also one at the top level of a script | known limit: it does not stop itself, however long it goes on; the functions that it calls do. V8 stops in it. Its frame would have to go on in the new code, which has other registers and other places |
| the variables around a function that was there already | only those that the function names itself, or that its old code had |
| two functions at one place, as in a class field with a class in it | keep their code if it is not certain which is which |
| functions made by a direct `eval` | stop if they use none of the variables around the `eval` |
| scripts read from bytecode | are listed without a source; nothing stops in them |
| block coverage | counts nothing in functions that have no traps yet |
| after the last session has gone | code without traps comes back; a function that runs gets it when its last frame is gone |

Exceptions and `debugger` statements stop in all code, with traps or without.

WebAssembly is different: a module gets its traps when the debugger is enabled,
also one that is older, as soon as no function of any module runs, and is
interpreted while they are there. It gets its compiled code back under the same
condition.

Without `JS_KeepScripts` a session's `Debugger.disable` only *disarms* the
handler. Removing it would leave everything parsed afterwards without traps, for
good.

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
| asynchronous stacks | promises are followed by the agent. Timers and other tasks show up when the embedder calls `qjs_cdp_async_task_scheduled` and the three functions beside it. The last 8,192 stacks are kept |
| `Debugger.setScriptSource` | refused, as in V8 itself, which has dropped it |
| `Network`, `Page`, `NodeWorker`, ... | belong to the embedder, see below |

## Methods of the embedder

The agent knows the domains `Runtime`, `Debugger`, `Console`, `Profiler`,
`HeapProfiler` and `Schema`. It hands every other method to `other_method` of
`QJSCDPClient`, which returns the result as JSON, or `NULL` for "wasn't found".
DevTools, for example, asks for the network when it connects:

```c
static char *other_method(void *opaque, void *session, const char *method, const char *params) {
  return strcmp(method, "Network.enable") == 0 ? strdup("{}") : NULL;
}
```

## DevTools

`test/devtools-server.c` runs a program and lets DevTools connect, as
`node --inspect` does; it listens on 127.0.0.1 only. `test/devtools-test.mjs`
drives DevTools with it and with node, and compares what the panels show:

```sh
node modules/cdp/test/devtools-test.mjs --chrome CHROME --server BUILD/devtools-server --out DIR
```

DevTools also calls `Network.setBlockedURLs`, `setAttachDebugStack`,
`overrideNetworkState`, `emulateNetworkConditionsByRule` and
`configureDurableMessages` when it connects. They set up a network panel, which
the engine has nothing for; node refuses the same five, and DevTools goes on.

It fails when something differs that is not in this list:

| | |
|---|---|
| node's console prints too | node reports a second message for some calls of `console` |
| `setTimeout` above the asynchronous part of a stack | node calls its timers `Timeout`; the embedder chooses the name |
| completion and values while typing | V8 refuses to construct a class with private fields without side effects, this agent does it |
| scope `Module` | has all variables of the module; V8 keeps only those that a function uses |
| editing a script | node 24 has an older V8, which could do it |
| coverage | a class counts from its beginning, not from its constructor |
| times of functions that are called in a loop | V8 counts code that it has inlined for the caller |
| `columnNumber`, `fileName` and `lineNumber` of a function | the engine has these accessors on `Function.prototype` |
| `immutable` of an `ArrayBuffer`, the name in `wasm://wasm/NAME` | V8 is newer than the one in node 24 |
| small functions of WebAssembly | are compiled into their caller and counted for it; without a name they are `wasm-function[N]`, as in V8 |

`error.stack` names the functions of WebAssembly as V8 does. In compiled code it does not know as much about some places:

- A trap has the byte it happened at (`:0x35`) if it is an `unreachable` or an access to a memory. Of any other, such as a division by zero, only the
  function is named, and if that was compiled into its caller, only the caller.
- When the stack is full, the calls have no byte.

## Using it


```c
QJSCDPAgent *agent = qjs_cdp_new(ctx, 1, send_to_frontend, socket);

qjs_cdp_send_message(agent, session, text, len);  /* any thread */
qjs_cdp_poll(agent);                      /* JS thread */

qjs_cdp_script_loaded(agent, url, source);  /* after evaluating each script */
```
