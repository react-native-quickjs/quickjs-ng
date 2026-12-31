---
description: Control the JIT, save profiles, and compile machine code ahead of time.
outline: [2, 3]
---

# JIT and ahead-of-time compilation

The functions marked with <Badge type="warning" text="QJS_JIT" /> are there in builds with `-DQJS_JIT=ON`. See [JIT and ahead-of-time compilation](../performance/jit) for how to use them together.

Declared in `quickjs.h`.

## Controlling the JIT

### JS_SetJITMode <Badge type="warning" text="QJS_JIT" /> {#JS_SetJITMode}

```c
void JS_SetJITMode(JSRuntime *rt, int mode);
```

Sets how much the JIT does. A change applies to code compiled from then on, and turning the optimizer off throws its code away.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `mode` | One of the [modes](#JS_JIT). A new runtime starts with `JS_JIT_FULL`. |

### JS_GetJITMode <Badge type="warning" text="QJS_JIT" /> {#JS_GetJITMode}

```c
int JS_GetJITMode(JSRuntime *rt);
```

Reads the mode, or why the runtime has no JIT.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

**Returns** One of the [modes](#JS_JIT), or a negative number when there is no JIT.

### JS_JIT_* modes {#JS_JIT}

| Value | Meaning |
|---|---|
| `JS_JIT_OFF` | Everything is interpreted |
| `JS_JIT_BASELINE` | Compile quickly from templates |
| `JS_JIT_FULL` | Optimize hot code too |
| `JS_JIT_AHEAD` | Use only code that was compiled ahead of time |
| `JS_JIT_NO_MEMORY` | No JIT: there was too little memory |
| `JS_JIT_NO_EXEC` | No JIT: the system gives no memory for machine code |
| `JS_JIT_NO_LAYOUT` | No JIT: the engine was built wrongly |

### JS_SetJITMemoryLimit <Badge type="warning" text="QJS_JIT" /> {#JS_SetJITMemoryLimit}

```c
void JS_SetJITMemoryLimit(JSRuntime *rt, size_t bytes);
```

Limits the machine code of a runtime.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `bytes` | The limit in bytes. |

## Profiles

A profile lists the hot functions of a program. Give it to a later run, and those functions are compiled at their first call. It holds no machine code and works on every processor. A wrong or old profile costs time, but does no harm.

### JS_WriteJITProfile <Badge type="warning" text="QJS_JIT" /> {#JS_WriteJITProfile}

```c
uint8_t *JS_WriteJITProfile(JSRuntime *rt, size_t *psize);
```

Writes what this run has learned about its hot functions.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `psize` | Receives the length in bytes. |

**Returns** The profile, or `NULL` without a JIT. Free it with [`js_free_rt()`](./memory#js_free_rt).

### JS_SetJITProfile <Badge type="warning" text="QJS_JIT" /> {#JS_SetJITProfile}

```c
int JS_SetJITProfile(JSRuntime *rt, const uint8_t *buf, size_t size);
```

Gives a runtime the profile of an earlier run. Call it before the program is evaluated.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `buf` | The profile, which is copied, or `NULL` to remove the one that is set. |
| `size` | The length in bytes. |

**Returns** `0`, or `-1` when `buf` is no profile.

## Compiling ahead of time

These functions make machine code in an app that goes on running, without the build tools. They return `-1` on Windows and in builds with `QJS_JIT_AHEAD`.

### JS_StartJITTraining <Badge type="warning" text="QJS_JIT" /> {#JS_StartJITTraining}

```c
int JS_StartJITTraining(JSRuntime *rt, const char *lessons);
```

Makes a runtime learn everything that code compiled ahead of time needs. Call it right after [`JS_NewRuntime()`](./runtime#JS_NewRuntime), before the first context.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `lessons` | A file from [`JS_WriteJITLessons()`](#JS_WriteJITLessons), or `NULL`. |

**Returns** `0`, or `-1` when it cannot be done.

### JS_WriteJITCode <Badge type="warning" text="QJS_JIT" /> {#JS_WriteJITCode}

```c
int JS_WriteJITCode(JSRuntime *rt, const char *path);
```

Writes the compiled code to a file. The runtime goes on as before, and can be asked again.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `path` | The file. What a unit needs besides the code goes to the same name with `.links` added. |

**Returns** `0`, or `-1` when the runtime was not prepared or the file cannot be written. An incomplete file is never left behind.

### JS_LoadJITCode <Badge type="warning" text="QJS_JIT" /> {#JS_LoadJITCode}

```c
int JS_LoadJITCode(JSRuntime *rt, const char *path);
```

Runs with the code in a file and without the compiler, and notes what the code lacks. Call it right after [`JS_NewRuntime()`](./runtime#JS_NewRuntime), before the first context.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `path` | A file from [`JS_WriteJITCode()`](#JS_WriteJITCode). |

**Returns** `0`, or `-1` when the file cannot be read or was made for another engine or processor.

### JS_WriteJITLessons <Badge type="warning" text="QJS_JIT" /> {#JS_WriteJITLessons}

```c
int JS_WriteJITLessons(JSRuntime *rt, const char *path);
```

Writes what was noted since [`JS_LoadJITCode()`](#JS_LoadJITCode). The next training can start from it.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `path` | The file. |

**Returns** `0`, or `-1` when the file cannot be written.

### JSJITUnit {#JSJITUnit}

```c
typedef struct JSJITUnit {
    const uint8_t *head;
    uint64_t nhead;
    uint8_t *code;
    uint64_t *tables;
} JSJITUnit;
```

Code compiled ahead of time that is linked into the program. `jit/unit.mjs` writes an assembler file that defines one, so there is no need to fill it in by hand.

| Field | Description |
|---|---|
| `head` | Describes the unit. |
| `nhead` | The length of `head` in bytes. |
| `code` | The machine code. |
| `tables` | Tables that the code uses. |

### JS_GetJITUnitState <Badge type="warning" text="QJS_JIT" /> {#JS_GetJITUnitState}

```c
int JS_GetJITUnitState(JSRuntime *rt);
```

Tells whether the unit that is linked into the program is used.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

**Returns** `1` when this runtime uses it, `0` when there is none, `-1` when it was made for another engine or processor. The last is certain only after the first function of the program was loaded.

### JS_GetJITBuildID <Badge type="warning" text="QJS_JIT" /> {#JS_GetJITBuildID}

```c
const char *JS_GetJITBuildID(void);
```

Returns the build ID that the engine was built with, as set with `QJS_JIT_BUILD_ID`.

**Returns** The ID, or `""`. Do not free it.

## Testing the engine

These functions are there in builds with `-DQJS_JIT_DEBUG=ON`, for the tests of the engine.

### JS_JITTestFunction <Badge type="warning" text="QJS_JIT_DEBUG" /> {#JS_JITTestFunction}

```c
int JS_JITTestFunction(JSContext *ctx, JSValueConst func, int what);
```

<Badge type="danger" text="internal" />

Compiles a function when the test says so, without waiting for it to be hot.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `func` | The function. |
| `what` | `0` to only read the state, `1` to watch the function from now on, `2` to compile it with what was seen so far, and `2 + 4 * n` to also make the code leave at every `n`th check. |

**Returns** `0` when it is not compiled, `1` when it is watched, `2` when it has optimized code, `3` when it cannot be compiled, `-1` when `func` is no JavaScript function.

### JS_AtomicsTestWaiters <Badge type="warning" text="QJS_JIT_DEBUG" /> {#JS_AtomicsTestWaiters}

```c
int JS_AtomicsTestWaiters(const void *ptr);
```

<Badge type="danger" text="internal" />

Counts the threads that wait at an address with `Atomics.wait()`.

| Parameter | Description |
|---|---|
| `ptr` | The address. |

**Returns** The number of threads.
