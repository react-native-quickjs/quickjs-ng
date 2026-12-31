# Chrome DevTools Protocol (`modules/cdp`)

A pure-C Chrome DevTools Protocol (CDP) agent built directly on `<quickjs.h>` with no third-party dependencies and no auxiliary JavaScript runtime.

## Quick start

Build with `-DQJS_BUILD_CDP=ON` and link against `qjs_cdp`:

```c
#include "quickjs-cdp.h"

QJSCDPAgent *agent = qjs_cdp_new(ctx, 1, send_to_frontend, socket);

qjs_cdp_send_message(agent, session, text, len);  /* safe from any thread */
qjs_cdp_poll(agent);                              /* call on the JS thread */
qjs_cdp_script_loaded(agent, url, source);        /* after evaluating each script */
```

For multi-session / multi-context-group hosts (multiple independent frontends, custom domains via `other_method`, built-in `console` attachment), use `qjs_cdp_new_agent(rt, &client)` and `qjs_cdp_connect()`. See [quickjs-cdp.h](quickjs-cdp.h) and [docs/modules/cdp.md](../../docs/modules/cdp.md) for the full API walkthrough.

## How it works

- **Minimal & non-intrusive:** Protocol messages are parsed into and serialized from a lightweight ~400-line C `Json` struct tree. Handling CDP commands never allocates in, triggers GC on, or throws into the application's heap unless the frontend explicitly evaluates expressions, calls functions, or inspects objects.
- **Supported domains:** `Runtime`, `Debugger`, `Console`, `Profiler`, `HeapProfiler`, and `Schema`. Unrecognized methods (e.g. `Network.enable`, `Page.*`) are forwarded to `QJSCDPClient.other_method`.
- **Cross-thread pause loop:** When execution stops at a breakpoint, step, or exception inside `on_statement`, the JS thread stays inside `JS_Eval` running `pause_until_resumed`, which drains incoming messages from the thread-safe queue (or invokes your `qjs_cdp_set_wait_hook` callback if your host pumps sockets on the same thread) until resumed.
- **Live variable editing:** `Debugger.setVariableValue` writes directly into the paused frame via `JS_SetVariableAtLevel` so resuming runs with the updated value.
- **Exceptions & WebAssembly:** `Debugger.setPauseOnExceptions` (`none`, `caught`, `uncaught`, `all`) pauses at the throw site before unwinding—even in compiled code without traps. When debugging is active, WebAssembly modules switch to the interpreter (`JS_SetDebugWasm`) for stepping and switch back to compiled code afterward.

## Zero-overhead debugging until attach (`JS_KeepScripts`)

By default, `qjs_cdp_new` installs a trace handler immediately so statement traps are emitted at parse time (which prevents JIT compilation of instrumented functions).

To run at full JIT/AOT speed until a DevTools client actually attaches, call `JS_KeepScripts(rt, true)` before loading your first script. TurboJS retains script sources (sharing storage with `Function.prototype.toString`), recompiles affected scripts with statement traps (`JS_AddDebugStops`) when a debugging session activates, preserves existing closures, and strips traps (`JS_DropDebugStops`) once the last session detaches.

Known late-attach limits:

- Loops already executing when the first pause is requested finish their current frame before pausing (functions called from the loop do pause).
- Suspended async functions and generators resume with their existing bytecode and pause on their next invocation.
- Scripts loaded from raw/stripped bytecode have no source and cannot take statement breakpoints.
- Variables already optimized out in JIT frames appear as `undefined` and cannot be edited.

## Source map of files

| File | Responsibility |
|---|---|
| `quickjs-cdp.h` | Public C API (single-session and multi-session `QJSCDPClient`) |
| `quickjs-cdp.c` | Agent core, context tracking, cross-thread message queue, dispatch |
| `cdp-json.inc` | Minimal C JSON parser and serializer |
| `cdp-values.inc` | `objectId` ↔ live `JSValue` table and `RemoteObject` formatting |
| `cdp-runtime.inc` | `Runtime` and `Console` domains, evaluation, async stacks |
| `cdp-debugger.inc` | `Debugger` domain, breakpoints, stepping, pause loop, scope inspection |
| `cdp-profiler.inc` | `Profiler` (CPU + coverage) and `HeapProfiler` domains |
| `cdp-wasm.inc` / `cdp-wat.inc` | WebAssembly module listing, disassembly (WAT), and stepping |

## Testing

```bash
cmake -B build -DQJS_BUILD_CDP=ON -DQJS_BUILD_MODULE_TESTS=ON
cmake --build build
ctest --test-dir build -R cdp
```

`test/devtools-server.c` exposes a local `127.0.0.1` DevTools server for testing against Chrome DevTools directly, and `test/devtools-test.mjs` compares panel output against Node:

```bash
node modules/cdp/test/devtools-test.mjs --chrome CHROME --server build/devtools-server --out DIR
```
