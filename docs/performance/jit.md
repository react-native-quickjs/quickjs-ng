# JIT and ahead-of-time compilation

TurboJS runs JavaScript in several stages. Code starts in a fast interpreter, and functions that run often are compiled to machine code, either while the program runs or before you ship it.

```bash
cmake -B build -DCMAKE_C_COMPILER=clang -DQJS_JIT=ON
cmake --build build
```

This needs [Clang 19.1 or later](../guide/building#register-vm-jit-and-webassembly) and a 64-bit x86-64 or arm64 target.

| You want | Read |
|---|---|
| To know how it works | [Execution pipeline](#how-the-execution-pipeline-works) |
| To turn the JIT off or limit its memory | [Controlling the JIT](#controlling-the-jit-at-runtime) |
| A faster start of an app you run often | [Warm starts](#warm-starts-with-jit-profiles) |
| Fast code on iOS, or without generating code at run time | [Ahead-of-time compilation](#ahead-of-time-compilation) |

All functions are in the [JIT part of the API reference](../api/jit).

## How the execution pipeline works

<ExecutionPipelineDiagram />

### 1. Register VM (`QJS_REGVM`)

TurboJS's register-based bytecode VM is the default interpreter where the compiler allows it, and `QJS_JIT` always turns it on, together with the 64-bit NaN-boxed [`JSValue`](../api/values#JSValue) representation (`QJS_NAN_BOXING64`). Instead of pushing and popping operands on an operand stack inside a monolithic `switch`, each bytecode opcode is compiled as a dedicated handler dispatched via Clang's `musttail` tail calls and the `preserve_none` calling convention. That keeps key VM state in CPU registers across instructions, improves branch prediction, and gives the JIT a much cleaner, flatter instruction stream to analyze.

### 2. Baseline tier (`QJS_JIT_BASELINE`)

Before committing time to full optimization, warm functions can drop into a fast template-based baseline tier. At build time, `jit/tplgen.c` compiles the engine's own register-VM handlers with operand placeholders and extracts them into a native code template table. At runtime, baseline compilation stitches those machine-code stencils together with minimal compile-time overhead.

The baseline tier is enabled by default (`QJS_JIT_BASELINE=ON`) on native Linux, Android, and Windows x86-64 builds. It is automatically omitted on Apple platforms, cross-compilations, and `QJS_JIT_AHEAD=ON` builds.

### 3. Optimizing SSA JIT

Functions that stay hot are compiled by TurboJS's optimizing compiler for **x86-64** and **arm64**. Using feedback gathered during execution (call targets, property shapes, and observed types), it builds an SSA IR graph and runs several optimization passes before register allocation and native lowering:

- **Function inlining** — hot JS callees and supported native intrinsics are built directly into the caller's graph so surrounding type and shape knowledge propagates across call boundaries.
- **Value numbering & redundant check/load elimination** — eliminates duplicate guards and forwards known loads.
- **Loop optimizations** — hoists loop-invariant checks and loads out of loops, eliminates redundant bounds checks on counted loops, and removes unnecessary overflow guards.
- **Auto-vectorization** — simple counted loops performing arithmetic or integer reductions over typed arrays/numeric arrays are automatically vectorized (4× `int32` or 2× `float64` lanes) with runtime aliasing and overflow guards and a scalar tail loop.
- **Compiled RegExp matchers** — hot regular expressions are compiled directly to native x86-64/arm64 machine code with character-class lookup tables, prefix-tree alternations for keyword lists, and backtracking avoidance when lookahead or greedy runs make a resume frame unnecessary.

On Windows, the JIT targets x86-64 only and requires Clang 19+ via `-DCMAKE_C_COMPILER=clang`. See [Building on Windows](../guide/building#building-on-windows) for platform caveats.

## Controlling the JIT at runtime

A newly created [`JSRuntime`](../api/runtime#JSRuntime) starts in [`JS_JIT_FULL`](../api/jit#JS_JIT) mode (or `JS_JIT_AHEAD` if the engine was built with `QJS_JIT_AHEAD=ON` or linked with an AOT unit).

```c
/* Switch tiering mode for code compiled going forward */
JS_SetJITMode(rt, JS_JIT_OFF);       /* interpreter only */
JS_SetJITMode(rt, JS_JIT_BASELINE);  /* baseline templates only (drops optimized code) */
JS_SetJITMode(rt, JS_JIT_FULL);      /* baseline + optimizing JIT */
JS_SetJITMode(rt, JS_JIT_AHEAD);     /* use only linked AOT code + interpreter */

/* Cap executable memory allocated by the JIT for this runtime (bytes) */
JS_SetJITMemoryLimit(rt, 32 * 1024 * 1024);
```

Switching the optimizer off discards existing optimized code; changes apply to subsequent compilations.

The memory limit is 48 MB by default. When there is no room, the program goes on and further functions stay in the interpreter. If you set a limit below what is in use, the optimized code is thrown away.

Check whether the JIT is actually active with [`JS_GetJITMode(rt)`](../api/jit#JS_GetJITMode):

```c
int mode = JS_GetJITMode(rt);
if (mode < 0) {
    /* Negative values explain why JIT could not initialize:
     * JS_JIT_NO_MEMORY (-1): allocation failure during JS_NewRuntime
     * JS_JIT_NO_EXEC   (-2): OS denied executable memory mapping
     * JS_JIT_NO_LAYOUT (-3): incompatible engine build layout
     */
}
```

If you are building with `quickjs-embed.h` (`-DQJS_EMBED=ON`), [`JS_JITIsRunning(rt, &reason)`](../api/embed/runtime#JS_JITIsRunning) also returns a human-readable explanation string whenever the JIT is unavailable.

## Warm starts with JIT profiles

If your application starts up repeatedly and executes the same hot scripts, you can save a lightweight JIT profile at the end of one run and feed it into the next. Functions recorded as hot are compiled on their very first call instead of waiting to warm up through the interpreter.

```c
/* At shutdown of a warm run: capture profile */
size_t size = 0;
uint8_t *profile = JS_WriteJITProfile(rt, &size);
if (profile) {
    save_to_disk(profile, size);
    js_free_rt(rt, profile);
}

/* On the next startup, before evaluating scripts: load profile */
if (JS_SetJITProfile(rt, saved_profile, saved_size) < 0) {
    /* Not a valid profile; safe to ignore */
}
```

A few properties make JIT profiles easy to deploy:

- **No machine code inside.** Profiles only store function identities and hotness metadata, so a single profile works across x86-64 and arm64 and across OS versions.
- **Only with a JIT.** Without one, [`JS_WriteJITProfile()`](../api/jit#JS_WriteJITProfile) returns `NULL` and [`JS_SetJITProfile()`](../api/jit#JS_SetJITProfile) returns `-1`. The program runs as usual.
- **Safe if stale.** Passing an outdated or mismatched profile can only cost a little compile time—it never affects correctness. Pass `NULL` to `JS_SetJITProfile` to clear it.

## Ahead-of-time compilation

Ahead-of-time (AOT) compilation lets you ship native machine code linked straight into your app binary. The compiled functions sit in your executable's normal `.text` section, which means the OS code-signs, verifies, and maps them just like your C/C++ code—making native-speed JavaScript possible on **iOS, tvOS, watchOS, and visionOS** and in hardened server environments where runtime `W^X` / JIT code pages are forbidden.

Building your shipping binary with `-DQJS_JIT=ON -DQJS_JIT_AHEAD=ON` leaves the runtime JIT compiler out completely:

- Smaller binary size (the compiler passes and code generator are not compiled in).
- Linked AOT functions execute natively on the very first call.
- Everything not covered by the AOT unit runs smoothly in the register interpreter.

### Step 1: Align the build ID

Generated AOT machine code relies on internal engine offsets, helpers, and ABI conventions, so it is strictly bound to one CPU architecture and one build of TurboJS. By default, CMake hashes all engine sources, compiler flags, and options into `QJS_JIT_BUILD_ID`.

Because your training build has `QJS_JIT_AHEAD=OFF` and your shipping build has `QJS_JIT_AHEAD=ON`, their automatic hashes will differ. Pass the **same explicit `-DQJS_JIT_BUILD_ID=...`** to both builds, and change it whenever you update TurboJS or change engine build flags:

```bash
# Training build (on matching CPU architecture, e.g. arm64 macOS/Linux)
cmake -B build-train -DCMAKE_C_COMPILER=clang -DQJS_JIT=ON \
  -DQJS_JIT_BUILD_ID="app-2026-01"

# Shipping AOT-only build (e.g. iOS arm64)
cmake -B build-ship -DCMAKE_C_COMPILER=clang -DQJS_JIT=ON -DQJS_JIT_AHEAD=ON \
  -DQJS_JIT_BUILD_ID="app-2026-01"
```

You can inspect the compiled-in ID at runtime with [`JS_GetJITBuildID()`](../api/jit#JS_GetJITBuildID).

### Step 2: Run a training session

In your training build (note: training is not currently supported on Windows), call [`JS_StartJITTraining`](../api/jit#JS_StartJITTraining) right after [`JS_NewRuntime`](../api/runtime#JS_NewRuntime)—before creating any [`JSContext`](../api/context#JSContext)—run your app's typical user flows, and then dump the compiled code:

```c
JSRuntime *rt = JS_NewRuntime();
if (JS_StartJITTraining(rt, NULL) < 0) {
    /* handle error */
}

JSContext *ctx = JS_NewContext(rt);
/* ... evaluate your app bundle and exercise hot paths ... */

/* Writes "app.code" and the sidecar relocation file "app.code.links".
 * The runtime continues working normally; you can call this more than once. */
if (JS_WriteJITCode(rt, "app.code") < 0) {
    /* handle error */
}
```

#### Iterative refinement with lessons

Sometimes real-world workloads hit type shapes or paths that the initial training run missed. You can test a generated `.code` file in AOT mode using [`JS_LoadJITCode(rt, "app.code")`](../api/jit#JS_LoadJITCode) (which runs without the compiler, just like a linked AOT build, while recording misses) and save what was missing with [`JS_WriteJITLessons(rt, "app.lessons")`](../api/jit#JS_WriteJITLessons). On your next training run, pass `"app.lessons"` as the second argument to [`JS_StartJITTraining(rt, "app.lessons")`](../api/jit#JS_StartJITTraining) so the compiler incorporates those observations.

All of these functions return `-1` if the build or the system does not support them, so check the result.

### Step 3: Convert to an assembly unit

Turn `app.code` and the file `app.code.links` next to it into an assembly file with `jit/unit.mjs`. This script needs Node.js:

```bash
# Linux / Android (ELF, default)
node jit/unit.mjs app.code --format elf --out gen --name aot_unit

# macOS / iOS (Mach-O)
node jit/unit.mjs app.code --format macho --out gen --name aot_unit

# Windows (COFF)
node jit/unit.mjs app.code --format coff --out gen --name aot_unit
```

| Option | Default | Description |
|---|---|---|
| `--format` | `elf` | Object format of the target: `elf`, `macho` or `coff` |
| `--out` | current folder | Where to write the file |
| `--name` | `aot_unit` | Name of the file, without `.S` |

This emits `gen/aot_unit.S`, defining the global `qjs_jit_unit` symbol with read-only metadata, `.text` machine code, and zero-initialized runtime link tables.

### Step 4: Link and verify

Add the file to your program like any other source file. With CMake:

```cmake
enable_language(ASM)
target_sources(my_app PRIVATE gen/aot_unit.S)
```

Every [`JSRuntime`](../api/runtime#JSRuntime) in the process discovers and uses `qjs_jit_unit` automatically.

Verify at runtime (after loading your first script/function) that the unit was accepted:

```c
int state = JS_GetJITUnitState(rt);
/*  1: linked AOT unit is active
 *  0: no AOT unit linked into this binary
 * -1: linked unit does not match this engine build ID or CPU architecture
 */
```

If the state is `-1`, compare [`JS_GetJITBuildID()`](../api/jit#JS_GetJITBuildID) of both builds. They must be equal.

::: warning Bytecode and compile mode for AOT
AOT units match against the bytecode of functions loaded by your app. When evaluating scripts from source or `qjsc`, keep the compile mode consistent between your training run and shipping binary (TurboJS defaults to [`JS_COMPILE_FAST`](../api/eval#JS_SetCompileMode); see `JS_SetCompileMode` in `quickjs.h`).
:::
