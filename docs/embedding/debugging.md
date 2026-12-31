# Debugging and profiling

TurboJS includes built-in sampling CPU profiling, sampling allocation profiling, heap snapshots, code coverage, and an optional Chrome DevTools Protocol (CDP) agent. All profiler outputs use standard Chrome DevTools formats and work across interpreted, JIT-compiled, and ahead-of-time compiled code with zero overhead when inactive.

| Question | Tool |
|---|---|
| Where does the time go? | [CPU profile](#cpu-profiler) |
| What allocates so much? | [Allocation profile](#allocation-profiler) |
| What is still in memory, and why? | [Heap snapshot](#heap-snapshots) |
| Which code runs in my tests? | [Coverage](#code-coverage) |
| What happens in this function? | [Chrome DevTools](#interactive-debugging-with-chrome-devtools-modules-cdp) |
| I am writing a debugger of my own | [Debugger hooks](#writing-your-own-debugger) |

## Profiling from the command line

The `qjs` CLI can record any of the three DevTools profile formats directly:

```bash
# CPU profile — open in Chrome DevTools -> Performance
qjs --cpu-prof app.cpuprofile app.js
qjs --cpu-prof app.cpuprofile --cpu-prof-interval 500 app.js   # sample every 500 µs

# Sampling allocation profile — open in Chrome DevTools -> Memory -> Allocation sampling
qjs --heap-prof app.heapprofile app.js

# Heap snapshot at script exit — open in Chrome DevTools -> Memory -> Heap snapshot
qjs --heap-snapshot app.heapsnapshot app.js
```

## Profiling from C

All profiling functions live in `quickjs.h` (available whenever `JS_ENABLE_DEBUGGER` is enabled, which is the default). Free any JSON string returned by these functions with [`JS_FreeInspectText()`](../api/profiling#JS_FreeInspectText).

The reference has all of them under [Profiling and coverage](../api/profiling).

### CPU profiler

Samples call stacks roughly every `interval_us` microseconds (`0` defaults to `1000`). Multiple concurrent profiles are supported.

```c
uint32_t id = JS_StartCPUProfile(ctx, 1000);

/* ... run JS workload ... */

size_t len = 0;
char *json = JS_StopCPUProfile(ctx, id, &len);
if (json) {
    write_file("app.cpuprofile", json, len);
    JS_FreeInspectText(json);
}
```

### Allocation profiler

Samples allocations roughly every `interval` bytes (`0` defaults to `32768`), capturing up to `depth` stack frames (`0` defaults to `128`). By default only live allocations are included; pass [`JS_ALLOC_PROFILE_FREED`](../api/profiling#JS_StartAllocationProfile) and/or `JS_ALLOC_PROFILE_COLLECTED` to include memory reclaimed by refcounting or cycle collection.

```c
JS_StartAllocationProfile(ctx, 32768, 64, 0);

/* ... run JS workload ... */

size_t len = 0;
char *json = JS_GetAllocationProfile(ctx, &len);
if (json) {
    write_file("app.heapprofile", json, len);
    JS_FreeInspectText(json);
}
JS_StopAllocationProfile(ctx);
```

### Heap snapshots

[`JS_WriteHeapSnapshot`](../api/profiling#JS_WriteHeapSnapshot) streams everything reachable in the runtime—along with retainer edges—as standard `.heapsnapshot` JSON chunks to your write callback:

```c
static bool write_chunk(void *opaque, const char *text, size_t len) {
    FILE *f = opaque;
    return fwrite(text, 1, len, f) == len;
}

FILE *f = fopen("app.heapsnapshot", "wb");
JSHeapSnapshotOptions opt = {
    .opaque = my_host_ctx,
    .numbers = true,        /* include numeric values */
    .no_gc = false,         /* run GC first so dead objects aren't noise */
    .context_name = NULL,   /* optional callback naming each JSContext */
    .holds = NULL,          /* optional callback reporting host-held roots via JS_HeapSnapshotHold */
};
JS_WriteHeapSnapshot(rt, &opt, write_chunk, f);
fclose(f);
```

If you need to correlate objects between snapshots and live inspection, use [`JS_GetHeapObjectId(val)`](../api/profiling#JS_GetHeapObjectId), [`JS_GetHeapObjectById(ctx, id)`](../api/profiling#JS_GetHeapObjectById), and [`JS_QueryObjects(ctx, proto)`](../api/profiling#JS_QueryObjects).

### Code coverage

For functions compiled while a debug trace handler is active, [`JS_SetDebugCoverage(ctx, mode)`](../api/profiling#JS_SetDebugCoverage) tracks execution counts:

- `mode = 1` — function call counts (including counts of freed functions).
- `mode = 2` — block/branch range coverage in addition to function counts.
- `mode = 0` — disable coverage.

Retrieve results with [`JS_GetDebugCoverage(ctx, &funcs, flags)`](../api/profiling#JS_GetDebugCoverage) (supports `JS_DEBUG_COVERAGE_RESET`, `JS_DEBUG_COVERAGE_BINARY`, `JS_DEBUG_COVERAGE_PARTS`) and release them with [`JS_FreeDebugCoverage(ctx, funcs, count)`](../api/profiling#JS_FreeDebugCoverage).

Set the trace handler and the coverage mode before you evaluate the scripts you want to measure.

## Interactive debugging with Chrome DevTools (`modules/cdp`)

TurboJS ships a lightweight, self-contained C implementation of the Chrome DevTools Protocol in `modules/cdp` (`-DQJS_BUILD_CDP=ON`, target `qjs_cdp`). It implements `Runtime`, `Debugger`, `Console`, `Profiler`, `HeapProfiler`, and `Schema` without creating an auxiliary JavaScript runtime, and forwards unknown domains (such as `Network` or `Page`) to a host callback.

```c
#include "quickjs-cdp.h"

QJSCDPAgent *agent = qjs_cdp_new(ctx, 1, send_to_frontend, socket);

/* Call from your networking/WebSocket thread when a CDP JSON message arrives */
qjs_cdp_send_message(agent, session, msg, msg_len);

/* Call on the JS thread when idle/between tasks to process incoming commands */
qjs_cdp_poll(agent);
```

### Full speed until a debugger attaches

By default, attaching a CDP agent installs a statement trace handler immediately, which tells the parser to emit statement traps and prevents the JIT from compiling functions with traps.

If you want your application to run at **full JIT speed** in production and only pay debugging overhead while a DevTools client is actually attached, call [`JS_KeepScripts(rt, true)`](../api/debug-scripts#JS_KeepScripts) before loading your first script:

```c
JSRuntime *rt = JS_NewRuntime();
JS_KeepScripts(rt, true);
```

When `JS_KeepScripts` is enabled:

1. TurboJS retains script sources (sharing storage with `Function.prototype.toString`) while executing at full JIT/AOT speed.
2. When a DevTools session enables the debugger and sets a breakpoint or requests a pause, TurboJS transparently recompiles the affected scripts with statement traps ([`JS_AddDebugStops`](../api/debug-scripts#JS_AddDebugStops)) while preserving existing closures and captured variables.
3. When the last debugging session disconnects, TurboJS strips the traps ([`JS_DropDebugStops`](../api/debug-scripts#JS_DropDebugStops)) and the JIT resumes compiling hot functions as before.

WebAssembly modules behave the same way: when a debugger attaches, [`JS_SetDebugWasm`](../api/debug-scripts#JS_SetDebugWasm) switches modules to the interpreter so you can step through Wasm instructions, and switches them back to compiled native code once debugging ends.

## Writing your own debugger

The DevTools module uses only public functions, and so can you. The smallest debugger is a function that the engine calls before each statement:

```c
static int on_statement(JSContext *ctx, JSAtom file, JSAtom func,
                        int line, int col, int flags, void *opaque) {
    const char *name = JS_AtomToCString(ctx, file);
    printf("%s:%d:%d\n", name ? name : "?", line, col);
    JS_FreeCString(ctx, name);
    return 0;   /* another value ends the script */
}
```

```c
JS_SetDebugTraceHandler(ctx, on_statement, NULL);   /* before JS_Eval */
```

Inside the handler the program stands still, and you can look around:

| Task | Functions | Reference |
|---|---|---|
| Stop at statements, exceptions or on request | [`JS_SetDebugTraceHandler()`](../api/debug-hooks#JS_SetDebugTraceHandler), [`JS_SetDebugExceptionHandler()`](../api/debug-hooks#JS_SetDebugExceptionHandler), [`JS_RequestDebugInterrupt()`](../api/debug-hooks#JS_RequestDebugInterrupt) | [Hooks](../api/debug-hooks) |
| Read the call stack and local variables | [`JS_GetFrameInfoAtLevel()`](../api/debug-stack#JS_GetFrameInfoAtLevel), [`JS_GetLocalVariablesAtLevel()`](../api/debug-stack#JS_GetLocalVariablesAtLevel), [`JS_SetVariableAtLevel()`](../api/debug-stack#JS_SetVariableAtLevel), [`JS_EvalInStackFrame()`](../api/debug-stack#JS_EvalInStackFrame) | [Stack frames](../api/debug-stack) |
| List scripts and find lines for breakpoints | [`JS_SetDebugScriptHandler()`](../api/debug-scripts#JS_SetDebugScriptHandler), [`JS_GetDebugStops()`](../api/debug-scripts#JS_GetDebugStops), [`JS_KeepScripts()`](../api/debug-scripts#JS_KeepScripts) | [Scripts and breakpoints](../api/debug-scripts) |
| Show a value without running code of the program | [`JS_GetDebugKind()`](../api/debug-inspect#JS_GetDebugKind), [`JS_GetDebugEntries()`](../api/debug-inspect#JS_GetDebugEntries), [`JS_GetDebugInternals()`](../api/debug-inspect#JS_GetDebugInternals) | [Inspecting values](../api/debug-inspect) |

## More about DevTools

See [Chrome DevTools (`modules/cdp`)](../modules/cdp) for the full CDP integration guide, multi-session client API, wait hooks, and async stack traces.
