# Memory and garbage collection

Classic QuickJS pairs immediate reference counting with a stop-the-world trial-deletion cycle collector. That keeps the engine tiny, but it has two well-known costs in real applications: hot code spends a lot of time incrementing and decrementing refcounts, and once a heap grows large, a full cycle collection can pause the main thread for tens or hundreds of milliseconds.

TurboJS avoids most of that work, and lets you choose what matters more: speed, little memory, or short pauses.

| Your program | Recommended setting |
|---|---|
| Runs scripts or batch jobs | Nothing. The default is the fastest |
| Must stay small | [`JS_SetGCBound()`](../api/memory#JS_SetGCBound), and a limit with [`JS_SetMemoryLimit()`](../api/runtime#JS_SetMemoryLimit) |
| Draws frames or reacts to touch | [`JS_SetGCPieces()`](../api/memory#JS_SetGCPieces), and [`JS_RunGCPieces()`](../api/memory#JS_RunGCPieces) when idle |
| Handles requests and is idle between them | [`JS_SetGCDeferred()`](../api/memory#JS_SetGCDeferred) and [`JS_RunPendingGC()`](../api/memory#JS_RunPendingGC) |
| Has many tiny runtimes | [`JS_SetNursery()`](../api/memory#JS_SetNursery) with `false` |

All functions are in the [memory part of the API reference](../api/memory).

## How TurboJS manages memory

<GcArchitectureDiagram />

### 1. Generational nursery

On 64-bit Unix-like platforms (Linux, macOS, Android, iOS, BSDs), each [`JSRuntime`](../api/runtime#JSRuntime) allocates short-lived objects from a dedicated per-runtime **nursery** backed by `mmap`. Objects that die young are reclaimed cheaply during minor collections without touching global reference counts or `malloc`/`free`.

- The nursery is **not available on Windows or WASI** (which do not use the mmap-based address-range scheme).
- If you are running many tiny runtimes or targeting an ultra-tight RAM budget where peak memory matters more than allocation throughput, you can disable the nursery before creating the first context:

```c
JSRuntime *rt = JS_NewRuntime();
JS_SetNursery(rt, false);   /* returns 0 before first JS_NewContext, -1 afterwards */
JSContext *ctx = JS_NewContext(rt);
```

### 2. Deferred reference counting (DRC)

Hot register-VM and JIT code does not update reference counts on every register move or temporary value. Instead, TurboJS tracks zero-count candidates and reconciles counts against live VM/JIT roots at safe points. Objects that are not part of a reference cycle are still freed promptly once reconciliation proves nothing holds them.

### 3. Cycle collection

Reference cycles (for example, closures capturing objects that point back to them, or doubly-linked structures) cannot be reclaimed by reference counting alone. TurboJS provides four ways to schedule and bound cycle collection depending on what your host cares about most.

## Choosing a GC strategy

### Default: yield-aware pacing

Out of the box, TurboJS optimizes for throughput. When a cycle collection finds little garbage, the engine widens the allocation threshold before scanning again (doubling the growth step up to a fraction of the live heap), and resets it as soon as a collection reclaims meaningful memory.

You can tune how aggressively the threshold backs off with [`JS_SetGCPacingCap`](../api/memory#JS_SetGCPacingCap):

```c
/* Number of consecutive unproductive collections allowed to widen the threshold.
 * 0 restores the unmodified fixed-threshold rule. */
JS_SetGCPacingCap(rt, 4);
```

The value goes from `0` to `8`, and `8` is the default. A larger value means fewer collections and more memory.

This default is fast for batch workloads and scripts, though a small program that continuously churns cyclic structures can temporarily grow well above its live set before a full scan runs.

### Bounded heap growth (`JS_SetGCBound`)

If you want to cap how much cyclic garbage can sit around waiting to be collected, enable bounded collection:

```c
JS_SetGCBound(rt, true);
```

With bounding enabled, TurboJS targets a ceiling of roughly **2× the live heap size after the last collection, plus 16 MB**. It can be toggled at any time—even from inside a JS-invoked C callback.

There is an honest trade-off between peak memory and CPU time, depending on how many cycles your workload allocates (measured on a desktop CPU, `false` → `true`):

| Workload | Peak memory | Longest pause | Total time |
|---|---:|---:|---:|
| Reactive store (MobX) | 199 MB → 58 MB | — | +10% |
| JS parser (espree) | 263 MB → 179 MB | — | +12% |
| TypeScript compiler | 306 MB → 265 MB | — | +4% |
| Doubly-linked list churn (40k nodes) | 899 MB → 45 MB | 105 ms → 10 ms | +46% |
| Doubly-linked list churn (1.2M nodes) | 995 MB → 244 MB | 146 ms → 94 ms | +96% |
| Workloads with few cycles | minimal change | minimal change | +0% to +3% |

### Incremental, time-sliced GC (`JS_SetGCPieces` & `JS_RunGCPieces`)

For interactive apps, games, and UI frameworks (like React Native) where a 50 ms stop drops frames, enable incremental collection (available on the **register VM**; returns `-1` on the stack VM):

```c
/* Aim for ~1 ms GC slices between pieces of JS execution (0 disables) */
JS_SetGCPieces(rt, 1000);
```

How it avoids long pauses:

1. **Age-based cohorts.** Objects promoted out of the nursery together usually die together. TurboJS groups newly promoted objects into cohorts and runs quick local trial-deletion sweeps over individual cohorts—reclaiming most short- and medium-lived cycles without ever touching the rest of the heap.
2. **Incremental whole-heap sweep.** When older cycles accumulate, the full-heap trial deletion is broken into multi-phase slices interleaved with normal JS execution.

Pair [`JS_SetGCPieces`](../api/memory#JS_SetGCPieces) with [`JS_RunGCPieces`](../api/memory#JS_RunGCPieces) in your event loop or end-of-frame idle budget so pending cleanup finishes while the app is waiting rather than mid-frame:

```c
/* After rendering a frame or draining pending events, lend up to 4 ms to the GC */
int next_ms = JS_RunGCPieces(rt, 4000);
/* next_ms == -1 : all caught up, nothing left to do (also when pieces are off)
 * next_ms ==  0 : more work is ready right now
 * next_ms >   0 : schedule another JS_RunGCPieces call in `next_ms` milliseconds
 */
```

Call `JS_RunGCPieces()` only from the event loop. If JavaScript is still running, it does nothing and returns `1`, so that you try again later.

If you follow the returned timer while the app is idle, leftover garbage is cleaned up within about a second and spare memory is returned to the OS.

::: warning Combining `JS_SetGCPieces` with [`JS_SetGCBound`](../api/memory#JS_SetGCBound)
When both are active, the collector steers toward the bound continuously. If your JS allocates cyclic garbage faster than slices can collect it and crosses the bound, the engine runs slices back-to-back and **each slice takes at least 1 ms** (even if `us` was set smaller) so memory cannot run away unbounded. Plan your frame budget accordingly.
:::

### Idle-time deferred collection (`JS_SetGCDeferred`)

If your host has a clear event-loop boundary (between UI frames, after handling an HTTP request, or while waiting on I/O) and wants **zero** automatic cycle collections while JS is actively running, defer them explicitly:

```c
/* Defer cycle collection; 0 derives a hard safety ceiling (4x the GC threshold) */
JS_SetGCDeferred(rt, true, 0);

for (;;) {
    run_next_task(ctx);  /* JS_Call, JS_ExecutePendingJob, etc. */

    if (host_is_idle() && JS_HasPendingGC(rt)) {
        /* Must be called with an empty JS call stack */
        JS_RunPendingGC(rt);
    }
}
```

- The third parameter (`limit`) is a hard byte ceiling past which TurboJS collects immediately anyway so an allocation loop cannot OOM the process. Pass `0` to derive a dynamic ceiling (`4×` the current GC threshold).
- Reference counting is unaffected: non-cyclic garbage is still freed normally.
- Call [`JS_RunPendingGC(rt)`](../api/memory#JS_RunPendingGC) (and [`JS_SetGCDeferred(rt, false, 0)`](../api/memory#JS_SetGCDeferred), which flushes any pending collection immediately) only when no JS frames are on the stack.

### A memory target (`JS_SetMemoryTarget`)

A limit ends a script. A target makes the engine use less memory before that:

```c
JS_SetMemoryTarget(rt, 32 * 1024 * 1024);
```

| Stage | Memory in use | What the engine does |
|---|---|---|
| 0 | up to 70% | Nothing. |
| 1 | from 70% | Bounds garbage as [`JS_SetGCBound`](../api/memory#JS_SetGCBound) does, and keeps less free memory. |
| 2 | from 85% | Also compiles no machine code, drops optimized code, collects everything whenever half of what is left has been used, and `JSON.parse` makes a short value that repeats only once. |
| 3 | from 95% | The same, also for a host that puts collections off. When what lives does not fit, it asks the [handler](../api/runtime#JS_SetMemoryHandler). Without one the script ends. |

A stage ends 5% below where it began. The target also sets how much the heap grows between two collections (1/32 of the target, at most 4 MB) and how large the nursery gets (1/16; none below 4 MB). A large target changes neither.

The target counts the memory of [`JS_GetMallocSize`](../api/memory#JS_GetMallocSize), machine code, WebAssembly memories that are not shared between threads, and what `JS_AdjustExternalMemory` reported. The process needs more than that: its own code, stacks and free parts of pages. Memory can pass the target for a moment, because nothing is collected inside of an allocation.

What it costs, measured with fixed work of Octane programs (JIT build, x86-64, peak memory of the process, processor cycles):

| Program | No target | With a target |
|---|---|---|
| Earley-Boyer | 110 MB | 64 MB: 66 MB, 1.26x the cycles<br>32 MB: 40 MB, 1.5x<br>16 MB: 26 MB, 1.7x |
| TypeScript | 205 MB | 160 MB: 172 MB, 1.13x<br>128 MB: 153 MB, 1.04x<br>96 MB: 128 MB, 2.1x |
| Splay | 114 MB | 96 MB: 110 MB, 2.4x (nearly all of it lives) |

With a target, a part of a string that is smaller than a sixteenth of it, as `slice()` or a regular expression returns it, is always a copy. Without one, a part of more than 1 KB refers to the whole string and keeps it in memory.

A target just above what lives costs the most: the engine then collects all the time. Without a target, nothing here costs anything.

### A store for large strings (`JS_SetLargeStore`)

A script can hold more text than its target allows. With a store it keeps running: when the memory in use comes near the target, the engine hands the characters of large strings to the host and frees them, those that were not used for longest first.

```c
static const JSLargeStore store = { my_put, my_get, my_drop, my_file };

JS_SetMemoryTarget(rt, 4 << 20);                /* first the target */
JS_SetLargeStore(rt, &store, 64 << 10);         /* strings of 64 KB and more may go */
```

- The script sees no difference. While there is enough memory nothing is written, and strings are read as fast as without a store, except in code of the JIT, which leaves them to slower functions.
- The characters are cut into blocks, and four blocks stay in memory. `length`, `charCodeAt()`, `[i]`, `slice()`, `indexOf()`, comparing and joining read one block at a time.
- Regular expressions, `split()`, `JSON.parse()`, `JS_ToCString()` and other functions need the whole string. It comes back for them, and can go again after that.
- `put` may refuse when the host has no room left. Then the string stays, and the memory handler is asked as without a store.
- A string whose characters the host has a pointer to from `JS_FlatString()` stays in memory.
- Strings are all that moves. Array buffers and the source text of functions stay.

See [`JS_SetLargeStore()`](../api/runtime#JS_SetLargeStore) for the functions of the host.

### Fixed memory for a runtime

On a small device the host can hand over one region, and the runtime never asks for more. Give [`JS_NewRuntime2()`](../api/runtime#JS_NewRuntime2) the functions of an allocator over that region:

```c
JSRuntime *rt = JS_NewRuntime2(&region_functions, &region);

JS_SetNursery(rt, false);                       /* the nursery has memory of its own */
JS_SetMemoryTarget(rt, size - size / 8);        /* so that it is collected before the region is full */
JSContext *ctx = JS_NewContext(rt);
```

- Use a build of the stack VM without the JIT and WebAssembly. It asks the system for nothing. The other builds take a few KB, and machine code, from the system.
- The runtime with one context takes about 230 KB (x86-64). Small objects are in pages of 4 KB, so an allocator that is good at blocks of that size is enough.
- When the region is full, the engine collects everything, gives empty pages back and goes on. If what lives leaves no room, the handler is asked, and without one the script ends with an out of memory error. The runtime stays usable.

[`tests/fixed-memory.c`](https://github.com/streetwriters/quickjs-turbo/blob/develop/tests/fixed-memory.c) has a complete allocator of about 100 lines.

## Hard limits and diagnostics

### Hard memory cap and GC threshold

```c
/* Hard ceiling on total memory allocated by the runtime (0 disables) */
JS_SetMemoryLimit(rt, 256 * 1024 * 1024);

/* Override the cycle-GC allocation trigger (bytes; (size_t)-1 disables automatic cycle GC) */
JS_SetGCThreshold(rt, 1024 * 1024);

/* Inspect current allocated bytes tracked by the runtime */
size_t used = JS_GetMallocSize(rt);

/* Collect all cycles now, whatever the settings are */
JS_RunGC(rt);
```

When the memory limit is reached, the allocation fails and the script ends with an out-of-memory error. A single large request (a long string, a large array or an `ArrayBuffer`) throws a `RangeError` that the script can catch, as long as a little memory is left. [`JS_GetGCThreshold()`](../api/memory#JS_GetGCThreshold) returns the current trigger.

### Where does the memory go?

[`JS_ComputeMemoryUsage()`](../api/memory#JS_ComputeMemoryUsage) counts objects, strings, functions and their sizes, and [`JS_DumpMemoryUsage()`](../api/memory#JS_DumpMemoryUsage) prints them as a table. The command line shows the same with `qjs -d`:

```c
JSMemoryUsage usage;
JS_ComputeMemoryUsage(rt, &usage);
JS_DumpMemoryUsage(stdout, &usage, rt);
```

To find out which objects keep others alive, take a [heap snapshot](../embedding/debugging#heap-snapshots).

### Checking liveness (`JS_IsLiveObject`)

If your host stores an uncounted pointer to a JS object (for example, in a native cache or weak table) and clears it in the object's finalizer, use [`JS_IsLiveObject(rt, obj)`](../api/memory#JS_IsLiveObject) before resurrecting or touching it:

- **Outside a finalizer:** returns `false` if the object is already queued to be freed by incremental GC ([`JS_SetGCPieces`](../api/memory#JS_SetGCPieces)), even if its finalizer hasn't run yet—you must not hand that object back to JS.
- **Inside a finalizer:** tells you whether another referenced object still has valid native data.

### Releasing spare pages (deep embedders)

In `quickjs-embed.h` (`-DQJS_EMBED=ON`), [`JS_ReleaseSpareMemory(rt)`](../api/embed/runtime#JS_ReleaseSpareMemory) returns cached nursery chunks and free heap pages to the OS (call with an empty JS stack when the app goes idle or enters the background—not after every GC, since the OS will have to re-fault pages on next allocation). You can also report off-heap allocations via [`JS_AdjustExternalMemory(rt, delta)`](../api/embed/runtime#JS_AdjustExternalMemory) and subscribe to GC lifecycle / near-limit / OOM callbacks via [`JS_SetGCHooks`](../api/embed/runtime#JS_SetGCHooks).
