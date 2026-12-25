---
sidebar_position: 4
---

# Signals and WebAssembly

This is about engines built with `QJS_WASM`, on 64-bit Linux, Android and macOS. On iOS and other systems, and in builds with
`-DQJS_WASM_GUARD=OFF`, compiled code compares every address with the size of the memory and no signals are used.

## Why there are signals

Compiled WebAssembly code reads and writes its memory without looking at the size. The addresses behind the memory are reserved and cannot be
accessed, so an access that is out of bounds stops the thread with `SIGSEGV` or `SIGBUS`. The engine's handler turns this into a
`WebAssembly.RuntimeError`. A module that never goes out of bounds never causes a signal.

The handler takes a signal only when both are true:

- the instruction that caused it is in code the engine compiled from WebAssembly
- the address belongs to the memory of the instance that is running

Everything else goes to the handlers that were installed before, with the same arguments. When there are none, the system's default action happens.

## Crash reporters

| The reporter is installed | What happens |
|---|---|
| before the first WebAssembly memory | Nothing to do. It gets every real crash and no traps. |
| later | It is first until the engine puts its handler in front again. An out-of-bounds access in that time is reported as a crash. |

The engine looks whether its handler is still the first one with every new memory, and once in 1024 calls from JavaScript or C into WebAssembly. To
close the gap completely, tell it right after the reporter has been installed:

```c
start_crash_reporter();
JS_InstallWasmSignalHandler();
```

The function can be called on any thread and as often as you like. It does nothing before the first WebAssembly memory exists.

Handlers the engine has found are all kept, and each gets a crash once, the last one installed first. This also works when a reporter passes the
signal on to the handler that was there before it, which is the engine's. On Android the system's own crash dump stays at the end of the chain.

## A handler of your own

A program that has to keep its own handler in front can ask the engine from it:

```c
static void on_signal(int sig, siginfo_t *info, void *context)
{
    if (JS_HandleWasmSignal(sig, info, context))
        return;             /* a trap: the thread goes on with an exception */
    /* a real crash */
}
```

Install it with `SA_SIGINFO | SA_ONSTACK`. When the function returns 1, return at once and leave `context` as it is. The engine still moves its own
handler to the front from time to time; the traps then no longer get to yours, and crashes do.

## Limits

- Do not unload a library whose handler the engine has seen. The engine keeps calling it, even if it has put the earlier handler back.
- A program that sets the signal back to `SIG_DFL` removes all handlers the engine knows of. The engine installs its own again.
- A debugger stops at these signals first. In `lldb` use `process handle SIGSEGV --stop false --pass true`, in `gdb` use
  `handle SIGSEGV nostop pass`.
- Each memory reserves several gigabytes of addresses, not of RAM. Sanitizers and limits on address space (`ulimit -v`) can make this fail.
