---
description: Record CPU and allocation profiles, write heap snapshots and measure coverage.
outline: [2, 3]
---

# Profiling and coverage

Profiles work for all code, whether it is interpreted or compiled, and cost nothing while none is running. Chrome DevTools opens the files.

Declared in `quickjs.h`. The functions need `JS_ENABLE_DEBUGGER`, which is on by default, and fail without it.

## CPU profile

### JS_StartCPUProfile {#JS_StartCPUProfile}

```c
uint32_t JS_StartCPUProfile(JSContext *ctx, uint32_t interval_us);
```

Starts recording where the program spends its time. Several profiles can run at once.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `interval_us` | The time between two samples in microseconds. `0` means 1000. |

**Returns** The number of the profile, or `0` on failure.

### JS_StopCPUProfile {#JS_StopCPUProfile}

```c
char *JS_StopCPUProfile(JSContext *ctx, uint32_t id, size_t *plen);
```

Ends a profile and returns it.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `id` | The number from [`JS_StartCPUProfile()`](#JS_StartCPUProfile). |
| `plen` | Receives the length in bytes. May be `NULL`. |

**Returns** The JSON text of a `.cpuprofile` file, or `NULL` when there is no such profile or not enough memory. Free it with [`JS_FreeInspectText()`](#JS_FreeInspectText).

```c
uint32_t id = JS_StartCPUProfile(ctx, 0);
/* run the program */
size_t len;
char *text = JS_StopCPUProfile(ctx, id, &len);
if (text) {
    fwrite(text, 1, len, file);
    JS_FreeInspectText(text);
}
```

## Allocation profile

### JS_StartAllocationProfile {#JS_StartAllocationProfile}

```c
bool JS_StartAllocationProfile(
    JSContext *ctx,
    size_t interval,
    int depth,
    int flags
);
```

Starts recording where the program allocates memory. Only one can run at a time.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `interval` | The number of bytes between two samples. `0` means 32768. |
| `depth` | How many stack frames to keep for each sample. `0` means 128. |
| `flags` | `0` to list only what is still in use. `JS_ALLOC_PROFILE_FREED` adds what was freed when nothing referred to it any more, and `JS_ALLOC_PROFILE_COLLECTED` adds what the collector freed. |

**Returns** `true`, or `false` when one is running already or there is not enough memory.

### JS_GetAllocationProfile {#JS_GetAllocationProfile}

```c
char *JS_GetAllocationProfile(JSContext *ctx, size_t *plen);
```

Returns what was recorded up to now. The recording goes on.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `plen` | Receives the length in bytes. May be `NULL`. |

**Returns** The JSON text of a `SamplingHeapProfile`, or `NULL` when none is running or there is not enough memory. Free it with [`JS_FreeInspectText()`](#JS_FreeInspectText).

### JS_StopAllocationProfile {#JS_StopAllocationProfile}

```c
void JS_StopAllocationProfile(JSContext *ctx);
```

Ends the recording and drops what was recorded. Read it first with [`JS_GetAllocationProfile()`](#JS_GetAllocationProfile).

| Parameter | Description |
|---|---|
| `ctx` | The context. |

### JS_FreeInspectText {#JS_FreeInspectText}

```c
void JS_FreeInspectText(char *text);
```

Frees a text that one of the profile functions returned.

| Parameter | Description |
|---|---|
| `text` | The text. |

## Heap snapshot

### JS_WriteHeapSnapshot {#JS_WriteHeapSnapshot}

```c
int JS_WriteHeapSnapshot(
    JSRuntime *rt,
    const JSHeapSnapshotOptions *opt,
    JSInspectWriteFunc *write,
    void *opaque
);
```

Writes everything that the runtime keeps alive, and what keeps it alive.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `opt` | The options, or `NULL` for the defaults. |
| `write` | Receives the JSON text of a `.heapsnapshot` file, piece by piece. |
| `opaque` | Passed to `write` unchanged. |

**Returns** `0`, or `-1` when `write` ended it, there is not enough memory, or another snapshot is being written.

### JSInspectWriteFunc {#JSInspectWriteFunc}

```c
typedef bool JSInspectWriteFunc(void *opaque, const char *text, size_t len);
```

Takes a piece of the snapshot.

| Parameter | Description |
|---|---|
| `opaque` | The pointer given to [`JS_WriteHeapSnapshot()`](#JS_WriteHeapSnapshot). |
| `text` | The text. |
| `len` | The length in bytes. |

**Returns** `true` to go on, `false` to end.

### JSHeapSnapshotOptions {#JSHeapSnapshotOptions}

```c
typedef struct JSHeapSnapshotOptions {
    void *opaque;
    bool numbers;
    bool no_gc;
    const char *(*context_name)(void *opaque, JSContext *ctx);
    void (*holds)(void *opaque, JSHeapSnapshotSink *sink);
} JSHeapSnapshotOptions;
```

Options for [`JS_WriteHeapSnapshot()`](#JS_WriteHeapSnapshot).

| Field | Description |
|---|---|
| `opaque` | Passed to the functions below. |
| `numbers` | Whether to show the values of numbers. |
| `no_gc` | `true` to not run a collection first. |
| `context_name` | Returns the name to show for a context. May be `NULL`. |
| `holds` | Calls [`JS_HeapSnapshotHold()`](#JS_HeapSnapshotHold) for each value that the host keeps alive. May be `NULL`. |

### JSHeapSnapshotSink {#JSHeapSnapshotSink}

```c
typedef struct JSHeapSnapshotSink JSHeapSnapshotSink;
```

The snapshot that is being written. It is handed to the `holds` function.

### JS_HeapSnapshotHold {#JS_HeapSnapshotHold}

```c
void JS_HeapSnapshotHold(
    JSHeapSnapshotSink *sink,
    JSValueConst v,
    const char *name
);
```

Tells a snapshot that the host keeps a value alive. Call it only in the `holds` function of [`JSHeapSnapshotOptions`](#JSHeapSnapshotOptions).

| Parameter | Description |
|---|---|
| `sink` | The snapshot. |
| `v` | The value. |
| `name` | The name to show for the reference. |

## Objects on the heap

### JS_GetHeapObjectId {#JS_GetHeapObjectId}

```c
uint64_t JS_GetHeapObjectId(JSValueConst v);
```

Returns the number that a value has in snapshots. It stays the same.

| Parameter | Description |
|---|---|
| `v` | The value. |

**Returns** The number, or `0` when the value has none.

### JS_GetHeapObjectById {#JS_GetHeapObjectById}

```c
JSValue JS_GetHeapObjectById(JSContext *ctx, uint64_t id);
```

Finds an object by its number. It walks the whole heap.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `id` | The number from a snapshot or [`JS_GetHeapObjectId()`](#JS_GetHeapObjectId). |

**Returns** The object, or `JS_UNDEFINED` when there is none. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_QueryObjects {#JS_QueryObjects}

```c
JSValue JS_QueryObjects(JSContext *ctx, JSValueConst proto);
```

Finds all objects that have an object among their prototypes, such as all instances of a class. It runs a collection first.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `proto` | The prototype. |

**Returns** An array, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

## Coverage

### JS_SetDebugCoverage {#JS_SetDebugCoverage}

```c
void JS_SetDebugCoverage(JSContext *ctx, int mode);
```

Chooses what is counted. It works for functions that were compiled while a trace handler was set.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `mode` | `0` to stop. `1` to count calls, starting at zero. `2` to also count the parts of functions that are compiled from now on, such as branches and loops. |

### JS_GetDebugCoverage {#JS_GetDebugCoverage}

```c
int JS_GetDebugCoverage(JSContext *ctx, JSDebugCoverage **functions, int flags);
```

Returns the counts, by script and position. Functions that never ran are listed when the one around them did.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `functions` | Receives the list. Free it with [`JS_FreeDebugCoverage()`](#JS_FreeDebugCoverage). |
| `flags` | A combination of `JS_DEBUG_COVERAGE_RESET` to start again at zero, `JS_DEBUG_COVERAGE_BINARY` to get only `0` and `1`, and `JS_DEBUG_COVERAGE_PARTS` to get the parts of functions. |

**Returns** The number of functions, or `-1` when there is not enough memory.

### JSDebugCoverage {#JSDebugCoverage}

```c
typedef struct JSDebugCoverage {
    uint32_t script;
    JSAtom name;
    int start, end;
    uint32_t count;
    int nranges;
    struct JSDebugCoverageRange { int start, end; uint32_t count; } *ranges;
} JSDebugCoverage;
```

The counts of a function.

| Field | Description |
|---|---|
| `script` | The number of the script, as in [`JSDebugScript`](./debug-scripts#JSDebugScript). |
| `name` | The name of the function. |
| `start` | Where it starts, in UTF-16 units from the start of the script. |
| `end` | Where it ends. |
| `count` | How often it was called. |
| `nranges` | The number of parts, or `0` when they were not counted. |
| `ranges` | The parts. The first is the function itself, and the others are those whose count differs from what is around them. |

### JS_FreeDebugCoverage {#JS_FreeDebugCoverage}

```c
void JS_FreeDebugCoverage(JSContext *ctx, JSDebugCoverage *functions, int count);
```

Frees a list from [`JS_GetDebugCoverage()`](#JS_GetDebugCoverage).

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `functions` | The list. |
| `count` | The number of functions. |
