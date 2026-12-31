# Signals and WebAssembly

When TurboJS is built with `-DQJS_WASM=ON` and `-DQJS_WASM_GUARD=ON` (the default on 64-bit Linux, Android, macOS, and Windows), compiled WebAssembly code relies on virtual-memory guard pages and OS fault handlers to catch out-of-bounds memory accesses at zero runtime cost.

On iOS (where virtual address space is tighter) and in builds with `-DQJS_WASM_GUARD=OFF`, compiled WebAssembly code emits explicit bounds comparisons on every load and store, and **no signal or exception handlers are installed**.

You need this page only if your program has a crash reporter or a handler for `SIGSEGV` of its own. The functions are in the [WebAssembly reference](../api/wasm#JS_InstallWasmSignalHandler).

## How guard-page bounds checking works

<WasmGuardDiagram />

Every WebAssembly linear memory reserves a large contiguous virtual address range (around 6 GB of virtual address space—**not** physical RAM) with inaccessible guard pages mapped immediately past the active memory size.

- Normal in-bounds loads and stores execute with zero bounds-check instructions.
- If a WebAssembly module accesses an address out of bounds, the CPU faults (`SIGSEGV` or `SIGBUS` on Unix; `EXCEPTION_ACCESS_VIOLATION` via a Vectored Exception Handler on Windows).
- TurboJS's handler checks two conditions:
  1. The faulting instruction address lies inside TurboJS-compiled WebAssembly code.
  2. The faulting memory address falls inside the active instance's guarded linear memory region.
- If both match, the handler redirects execution to raise a standard `WebAssembly.RuntimeError` ("out of bounds memory access"). A module that stays in bounds never triggers a fault.
- Anything that fails either check is treated as a real crash and forwarded verbatim to previously installed handlers (or the OS default crash action).

## Working cleanly with crash reporters

If your application integrates a crash reporter (such as Crashpad, Breakpad, Sentry, or PLCrashReporter), the order in which handlers are registered matters:

| When your crash reporter initializes | What happens |
|---|---|
| **Before** the first `WebAssembly.Memory` is created | Works automatically. TurboJS chains its handler in front of the crash reporter, so Wasm traps become JS exceptions and real crashes flow directly to your reporter. |
| **After** the first `WebAssembly.Memory` is created | Your crash reporter sits in front of TurboJS until the engine re-checks handler order (on the next new memory or every 1,024 JS/C → Wasm calls). An out-of-bounds Wasm trap during that window would look like a native crash. |

To close that window immediately, call [`JS_InstallWasmSignalHandler()`](../api/wasm#JS_InstallWasmSignalHandler) right after initializing your crash reporter:

```c
start_crash_reporter();
JS_InstallWasmSignalHandler();
```

`JS_InstallWasmSignalHandler()` is thread-safe, idempotent, and safe to call on any platform (it is a no-op if guard pages are disabled or before the first WebAssembly memory is created).

TurboJS keeps track of every handler it discovers in the chain and invokes each real-crash handler at most once (most recently installed first), avoiding infinite forwarding loops even when a crash reporter forwards signals back to the previous handler. On Android, the system crash dumper stays at the end of the chain.

## Integrating with your own signal or exception handler

If your host application must keep its own `SIGSEGV`/`SIGBUS` handler (or Windows Vectored Exception Handler) at the front of the chain, delegate WebAssembly faults explicitly with [`JS_HandleWasmSignal`](../api/wasm#JS_HandleWasmSignal):

### Unix (`SA_SIGINFO | SA_ONSTACK`)

```c
static void my_signal_handler(int sig, siginfo_t *info, void *context) {
    if (JS_HandleWasmSignal(sig, info, context)) {
        /* Handled as a WebAssembly trap; return immediately without modifying context */
        return;
    }

    /* Real crash: log, dump, or forward to previous handler */
}
```

Install your handler with `SA_SIGINFO | SA_ONSTACK`. If you are also building with `quickjs-embed.h` (`-DQJS_EMBED=ON`) and want to prevent TurboJS from installing or re-ordering signal handlers at all, call [`JS_KeepSignalHandlers()`](../api/embed/runtime#JS_KeepSignalHandlers) once before creating the first runtime.

### Windows (Vectored Exception Handler)

On Windows, pass the exception code, `EXCEPTION_RECORD *`, and `CONTEXT *` to [`JS_HandleWasmSignal`](../api/wasm#JS_HandleWasmSignal):

```c
static LONG WINAPI my_veh(PEXCEPTION_POINTERS ep) {
    if (JS_HandleWasmSignal((int)ep->ExceptionRecord->ExceptionCode,
                            ep->ExceptionRecord,
                            ep->ContextRecord)) {
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
```

## Debugging and operational caveats

- **Debuggers intercept `SIGSEGV` first.** When debugging a program that intentionally triggers WebAssembly out-of-bounds traps, tell your debugger to pass `SIGSEGV` through without stopping:
  - **LLDB:** `process handle SIGSEGV --stop false --pass true`
  - **GDB:** `handle SIGSEGV nostop pass`
- **Virtual address space limits.** Each guarded WebAssembly memory reserves several gigabytes of virtual address space (not physical memory). Strict `ulimit -v` caps or sanitizers with heavy shadow-memory layouts can cause memory reservation to fail—build with `-DQJS_WASM_GUARD=OFF` if you run under tight virtual-memory quotas.
- **Do not `dlclose` libraries with registered handlers.** Once TurboJS has chained a signal handler from a dynamically loaded library, keep that library loaded for the lifetime of the process so the chain never jumps into unmapped code.
- **Resetting to `SIG_DFL`.** If host code resets `SIGSEGV`/`SIGBUS` to `SIG_DFL`, TurboJS drops its saved handler chain and re-installs its own handler on the next check.
