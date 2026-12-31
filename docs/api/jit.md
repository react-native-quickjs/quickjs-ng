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

## Compiled units

### qjs_aot_runtime_bound {#qjs_aot_runtime_bound}

```c
uint32_t qjs_aot_runtime_bound(JSRuntime *rt);
```

Counts the functions of a runtime that run code of a compiled unit. A unit serves one runtime at a time: the first one to use a function keeps it, and others interpret.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

**Returns** The number of functions.

### qjs_aot_runtime_bundle {#qjs_aot_runtime_bundle}

```c
uint64_t qjs_aot_runtime_bundle(JSRuntime *rt);
```

Returns which program the unit was made for.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

**Returns** The tag of the program, or `0` when there is none.

## Facts

::: info For generated code
Code compiled ahead of time relies on facts, for example that `Array.prototype.push` is still the built-in one. A fact group watches one object, and tells the code when a fact no longer holds. Compiled units call these functions, and a host does not have to.
:::

### JSAotFact {#JSAotFact}

```c
typedef struct JSAotFact JSAotFact;
```

A group of facts about one object. It is pending until [`qjs_aot_fact_validate()`](#qjs_aot_fact_validate) finds that the object matches, then valid until something changes the object, then broken for good. It belongs to the runtime of the context that made it.

### qjs_aot_fact_new {#qjs_aot_fact_new}

```c
JSAotFact *qjs_aot_fact_new(
    JSContext *ctx,
    JSValueConst obj,
    JSValueConst proto,
    uint32_t flags,
    const JSAtom *atoms,
    int natoms
);
```

<Badge type="danger" text="internal" />

Makes a group that watches an object. The current values of the listed properties are what it expects.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The object. |
| `proto` | The prototype to expect. Used with `QJS_AOT_FACT_PROTO`. |
| `flags` | `QJS_AOT_FACT_PROTO` to watch the prototype, `QJS_AOT_FACT_CLOSED` to allow no other own property, `QJS_AOT_FACT_FRESH` to break when the constructor is used while the group is still pending. |
| `atoms` | The names of own data properties to watch. You keep them. |
| `natoms` | The number of names. |

**Returns** The group, pending, or `NULL` when a property is missing or is no data property, or when `obj` cannot be watched.

### qjs_aot_fact_expect {#qjs_aot_fact_expect}

```c
int qjs_aot_fact_expect(
    JSContext *ctx,
    JSAotFact *g,
    JSAtom atom,
    JSValueConst val
);
```

<Badge type="danger" text="internal" />

Sets the value that a pending group expects of an own data property.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `g` | The group. |
| `atom` | The name of the property. You keep it. |
| `val` | The value to expect. |

**Returns** `0`, or `-1` when the group is not pending or there is not enough memory.

### qjs_aot_fact_expect_proto {#qjs_aot_fact_expect_proto}

```c
int qjs_aot_fact_expect_proto(JSContext *ctx, JSAotFact *g, JSValueConst proto);
```

<Badge type="danger" text="internal" />

Sets the prototype that a pending group expects.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `g` | The group. |
| `proto` | The prototype, or `JS_NULL`. |

**Returns** `0`, or `-1` when the group is not pending.

### qjs_aot_fact_absent {#qjs_aot_fact_absent}

```c
int qjs_aot_fact_absent(JSContext *ctx, JSAotFact *g, JSAtom atom);
```

<Badge type="danger" text="internal" />

Makes a pending group expect that the object has no own property of this name. Adding one breaks the group.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `g` | The group. |
| `atom` | The name of the property. You keep it. |

**Returns** `0`, or `-1` when the group is not pending or there is not enough memory.

### qjs_aot_fact_validate {#qjs_aot_fact_validate}

```c
int qjs_aot_fact_validate(JSContext *ctx, JSAotFact *g);
```

<Badge type="danger" text="internal" />

Compares the object with what a pending group expects, and makes the group valid when it matches.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `g` | The group. |

**Returns** The state afterwards, as from [`qjs_aot_fact_state()`](#qjs_aot_fact_state).

### qjs_aot_fact_state {#qjs_aot_fact_state}

```c
int qjs_aot_fact_state(const JSAotFact *g);
```

<Badge type="danger" text="internal" />

Returns the state of a group.

| Parameter | Description |
|---|---|
| `g` | The group. |

**Returns** `QJS_AOT_FACT_PENDING`, `QJS_AOT_FACT_VALID` or `QJS_AOT_FACT_BROKEN`.

### qjs_aot_fact_break {#qjs_aot_fact_break}

```c
void qjs_aot_fact_break(JSContext *ctx, JSAotFact *g);
```

<Badge type="danger" text="internal" />

Breaks a group and clears the bits that depend on it.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `g` | The group. |

### qjs_aot_fact_method {#qjs_aot_fact_method}

```c
JSAotFact *qjs_aot_fact_method(
    JSContext *ctx,
    JSValueConst holder,
    JSAtom atom,
    JSValueConst fn,
    const uint8_t *digest
);
```

<Badge type="danger" text="internal" />

Makes a group that watches a method: `holder` has an own data property whose value is `fn`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `holder` | The object with the method. |
| `atom` | The name of the method. You keep it. |
| `fn` | The function. |
| `digest` | The digest of the function's bytecode, 16 bytes, or `NULL` to not check it. |

**Returns** The group, valid, or `NULL` when it does not hold now.

### qjs_aot_fact_getter {#qjs_aot_fact_getter}

```c
JSAotFact *qjs_aot_fact_getter(
    JSContext *ctx,
    JSValueConst holder,
    JSAtom atom,
    JSValueConst fn,
    const uint8_t *digest
);
```

<Badge type="danger" text="internal" />

Makes a group that watches a getter: `holder` has an own accessor whose getter is `fn`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `holder` | The object with the getter. |
| `atom` | The name of the property. You keep it. |
| `fn` | The getter. |
| `digest` | The digest of the getter's bytecode, 16 bytes, or `NULL` to not check it. |

**Returns** The group, valid, or `NULL` when it does not hold now.

### qjs_aot_fact_proto_is {#qjs_aot_fact_proto_is}

```c
JSAotFact *qjs_aot_fact_proto_is(
    JSContext *ctx,
    JSValueConst obj,
    JSValueConst proto
);
```

<Badge type="danger" text="internal" />

Makes a group that watches the prototype of an object.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The object. |
| `proto` | The prototype, an object or `JS_NULL`. |

**Returns** The group, valid, or `NULL` when it does not hold now.

### qjs_aot_fact_depend {#qjs_aot_fact_depend}

```c
void qjs_aot_fact_depend(JSAotFact *g, uint32_t *word, uint32_t mask);
```

<Badge type="danger" text="internal" />

Ties bits of a 32-bit word to a group. They are set while the group is valid and cleared when it breaks.

| Parameter | Description |
|---|---|
| `g` | The group. |
| `word` | The word, which has to outlive the group. |
| `mask` | The bits. |

### qjs_aot_fact_depend64 {#qjs_aot_fact_depend64}

```c
void qjs_aot_fact_depend64(JSAotFact *g, uint64_t *word, uint64_t mask);
```

<Badge type="danger" text="internal" />

Ties bits of a facts word to a group. A break clears them, and only [`qjs_aot_facts_commit()`](#qjs_aot_facts_commit) sets them.

| Parameter | Description |
|---|---|
| `g` | The group. |
| `word` | The facts word. Call [`qjs_aot_facts_undepend()`](#qjs_aot_facts_undepend) before its memory goes away. |
| `mask` | The bits. |

### qjs_aot_layout_depend {#qjs_aot_layout_depend}

```c
int qjs_aot_layout_depend(
    JSContext *ctx,
    uint32_t layout_id,
    uint64_t *word,
    uint64_t mask
);
```

<Badge type="danger" text="internal" />

Ties bits of a facts word to a layout, which is broken when an object that has it is changed in a way it does not allow.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `layout_id` | The number of the layout, `1` to `63`. |
| `word` | The facts word. |
| `mask` | The bits. |

**Returns** `1` on success, `0` when the layout is broken already and the bits were cleared, `-1` for a bad number or without memory.

### qjs_aot_facts_commit {#qjs_aot_facts_commit}

```c
int qjs_aot_facts_commit(JSContext *ctx, uint64_t *word, uint64_t mask);
```

<Badge type="danger" text="internal" />

Sets bits of a facts word if everything they depend on holds.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `word` | The facts word. |
| `mask` | The bits. |

**Returns** `1` when the bits were set, `0` when something does not hold and none was set.

### qjs_aot_facts_undepend {#qjs_aot_facts_undepend}

```c
void qjs_aot_facts_undepend(JSContext *ctx, uint64_t *word);
```

<Badge type="danger" text="internal" />

Forgets everything that the bits of a facts word depend on. The word keeps its value.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `word` | The facts word. |

### qjs_aot_facts_breaks {#qjs_aot_facts_breaks}

```c
uint32_t qjs_aot_facts_breaks(JSRuntime *rt);
```

<Badge type="danger" text="internal" />

Counts the groups of a runtime that were broken.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

**Returns** The number of breaks.

### qjs_aot_layouts_broken {#qjs_aot_layouts_broken}

```c
uint64_t qjs_aot_layouts_broken(JSRuntime *rt);
```

<Badge type="danger" text="internal" />

Returns which layouts are broken.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

**Returns** A bit for each layout: bit `k - 1` stands for layout `k`.

### QJS_AOT_FACTS_OK {#QJS_AOT_FACTS_OK}

```c
bool QJS_AOT_FACTS_OK(word, mask);
```

<Badge type="danger" text="internal" />

Checks whether bits of a facts word are all set. Compiled code does this before it relies on the facts. This is a macro.

| Parameter | Description |
|---|---|
| `word` | The facts word. |
| `mask` | The bits. |

**Returns** `true` when all are set.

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
