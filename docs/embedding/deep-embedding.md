# Deep embedding (`quickjs-embed.h`)

Most programs need only `quickjs.h`, which the [C API guide](./c-api) explains. `quickjs-embed.h` is for hosts with an object model of their own, such as a browser DOM, a layer with the interface of V8, or a full JavaScript runtime. It adds:

| You need | Section |
|---|---|
| Handles that cost nothing to copy | [Root slots](#shared-host-state-and-uncounted-root-slots) |
| Objects with internal fields | [Host objects](#host-objects-templates-and-internal-fields) |
| To catch every property access | [Interceptors](#property-interceptors) |
| C functions that compiled code calls directly | [Host functions](#host-functions-and-fast-c-typed-jit-calls) |
| Scripts for many contexts, and a code cache | [Scripts and modules](#scripts-modules-and-code-caching) |
| Several queues of promise jobs | [Jobs](#jobs-promises-and-continuation-data) |
| To stop a script from another thread | [Cross-thread control](#weak-cells-buffers-gc-hooks-and-cross-thread-control) |

Build the engine with `-DQJS_EMBED=ON` to have it:

```bash
cmake -B build-embed -DCMAKE_C_COMPILER=clang -DQJS_EMBED=ON -DQJS_JIT=ON
cmake --build build-embed
```

`QJS_EMBED=ON` requires **Clang**; on a **64-bit target** it automatically turns on the register VM (`QJS_REGVM=1`) and 64-bit NaN-boxed [`JSValue`](../api/values#JSValue)s (`QJS_NAN_BOXING64=1`). On 32-bit targets, or with `-DQJS_REGVM=OFF`, it comes with the stack VM: a `CallSite` then does not know `this`, interceptors are not asked for a property that the object has itself, and there are no collections in pieces. Without `QJS_EMBED=ON`, none of this code is compiled into the library.

<DeepEmbeddingDiagram />

## Ownership and safepoints

`quickjs-embed.h` follows the same [`JSValue`](../api/values#JSValue) / [`JSValueConst`](../api/values#JSValueConst) ownership convention as `quickjs.h`, with one key addition: **safepoints**.

- Unless explicitly documented as "not a safepoint" (for example [`JS_GetKind`](../api/embed/values#JS_GetKind), [`JS_IsDenseArray`](../api/embed/values#JS_IsDenseArray), [`JS_StringLength`](../api/embed/values#JS_StringLength), [`JS_GetBufferInfo`](../api/embed/buffers#JS_GetBufferInfo)), any function in `quickjs-embed.h` may allocate and trigger garbage collection.
- At a safepoint, any value not held by a reference count, a slot in the host's [`QJSHostState`](../api/embed/#QJSHostState), or a live JS frame may be collected.
- Functions run on the runtime's thread and do not execute user JS unless noted.

The [API reference](../api/embed/#rules) has a badge on every function that is not a safepoint, runs user code, or can be called from any thread.

## Shared host state and uncounted root slots

Instead of calling [`JS_DupValue`](../api/values#JS_DupValue) / [`JS_FreeValue`](../api/values#JS_FreeValue) on every temporary handle in a C++ handle scope, a host can share a contiguous array of **uncounted root slots** with the engine via [`QJSHostState`](../api/embed/#QJSHostState):

```c
QJSHostState hs = {
    .base = slot_buffer,
    .top = slot_buffer,
    .limit = slot_buffer + MAX_SLOTS,
};
JSRuntime *rt = JS_NewRuntime();
JS_SetHostState(rt, &hs);   /* call right after JS_NewRuntime; hs must outlive rt */
```

- Every [`JSValue`](../api/values#JSValue) in `[hs.base, hs.top)` is traced as a GC root at every safepoint without needing a reference count.
- TurboJS updates `hs.ctx`, `hs.ctx_slot` (backed by [`JS_SetContextHostValue`](../api/embed/#JS_SetContextHostValue)), and `hs.native_frame` automatically when switching contexts or crossing between JS and host callbacks.
- [`qjs_dup(rt, v)`](../api/embed/#qjs_dup) and [`qjs_uncount(rt, v)`](../api/embed/#qjs_uncount) provide inline refcount manipulation that properly records nursery objects and parks zero-count values via [`JS_CountReachedZero`](../api/embed/#JS_CountReachedZero).
- If a call needs more slots than there are up to `limit`, it throws a `RangeError`.

API: [Host state and counts](../api/embed/)

## Host objects, templates, and internal fields

For hosts that mirror V8's `ObjectTemplate` / `FunctionTemplate` model, `quickjs-embed.h` defines dedicated host classes ([`QJS_CLASS_HOST`](../api/embed/objects#QJS_CLASS_HOST), `QJS_CLASS_HOST_EXOTIC`, `QJS_CLASS_HOST_DATA`, `QJS_CLASS_HOST_FUNCTION`, `QJS_CLASS_HOST_CALLABLE`, `QJS_CLASS_HOST_CALLABLE_EXOTIC`):

- **[`QJSHostTemplate`](../api/embed/objects#QJSHostTemplate)** describes an object's inheritance chain (`depth`, `chain`), internal field count (`n_fields`, up to 255), optional property interceptors (`interceptors`), and optional callable behavior (`call`).
- **[`JS_NewHostObject(ctx, tmpl, proto)`](../api/embed/objects#JS_NewHostObject)** allocates a host object directly outside the nursery (so its address never moves) with inline storage for internal fields. Each field can store either a counted [`JSValue`](../api/values#JSValue) ([`JS_SetHostFieldValue`](../api/embed/objects#JS_SetHostFieldValue)) or an uncounted C pointer ([`JS_SetHostFieldPointer`](../api/embed/objects#JS_SetHostFieldPointer)); the engine automatically marks and frees value fields during GC.
- **[`JS_NewHostData(ctx, payload, proto)`](../api/embed/objects#JS_NewHostData)** creates a lightweight payload object (`QJS_CLASS_HOST_DATA`) with three host data words.
- **[`JS_SetHostHooks(rt, &hooks)`](../api/embed/objects#JS_SetHostHooks)** registers global `finalize` and `mark` callbacks for host object classes.

This creates an object with one internal field that points to a C struct:

```c
static const QJSHostTemplate *const node_chain[1];
static const QJSHostTemplate node_template = {
    .depth = 0,          /* no parent template */
    .n_fields = 1,
    .chain = node_chain, /* chain[depth] has to be the template itself */
};
static const QJSHostTemplate *const node_chain[1] = { &node_template };
```

```c
JSValue node = JS_NewHostObject(ctx, &node_template, proto);
if (!JS_IsException(node))
    JS_SetHostFieldPointer(node, 0, my_node);
```

A template must not move, and it must live until the runtime is freed.

API: [Host objects](../api/embed/objects)

## Property interceptors

A [`QJSHostTemplate`](../api/embed/objects#QJSHostTemplate) can attach a [`QJSInterceptors`](../api/embed/objects#QJSInterceptors) table (`get`, `set`, `query`, `descriptor`, `define`, `remove`, `names`) that intercepts property operations before falling through to the object's own properties:

- Return `0` to fall through to normal property lookup/mutation.
- Return `1` when handled.
- Return `2` (for `set`, `define`, `remove`) to refuse the operation with standard JS strict/sloppy semantics.
- Return `-1` if an exception is pending.

When your host needs to inspect or modify the object's real underlying properties without re-entering interceptors, use [`JS_GetRealProperty`](../api/embed/objects#JS_GetRealProperty), [`JS_GetRealOwnProperty`](../api/embed/objects#JS_GetRealOwnProperty), [`JS_DefineRealProperty`](../api/embed/objects#JS_DefineRealProperty), and [`JS_DeleteRealProperty`](../api/embed/objects#JS_DeleteRealProperty).

API: [Interceptors](../api/embed/objects#QJSInterceptors)

## Host functions and fast C-typed JIT calls

[`JS_NewHostFunction(ctx, &fn, owner, name, length)`](../api/embed/functions#JS_NewHostFunction) creates a host-backed callable with optional signature receiver validation (`receiver`), constructor instantiation (`instance` / `instantiate`), and zero-wrapper calling via [`QJSHostCall`](../api/embed/functions#QJSHostCall) (whose `argv` and `implicit` slots live directly in the host's root stack).

A callback finds its arguments in slots and writes its result into one:

```c
static void add_cb(const QJSHostCall *info) {
    /* argv[-1] is `this`; implicit[0] is the result; implicit[1] is new.target */
    QJSHostState *hs = info->host_state;
    double a = 0, b = 0;

    if (info->argc >= 2 &&
        !JS_ToFloat64(hs->ctx, &a, info->argv[0]) &&
        !JS_ToFloat64(hs->ctx, &b, info->argv[1]))
        info->implicit[0] = JS_NewFloat64(hs->ctx, a + b);
}

static const QJSHostFn add_fn = { .cb = add_cb, .data = JS_UNDEFINED };
```

```c
/* the owner carries the pointer to add_fn, and the function keeps it alive */
JSValue owner = JS_NewHostData(ctx, (void *)&add_fn, JS_NULL);
JSAtom name = JS_NewAtom(ctx, "add");
JSValue add = JS_NewHostFunction(ctx, &add_fn, owner, name, 2);
JS_FreeAtom(ctx, name);
JS_FreeValue(ctx, owner);
```

### Fast API calls (`QJSFastFn`)

For hot C bindings (such as graphics, audio, or typed-buffer operations), a [`QJSHostFn`](../api/embed/functions#QJSHostFn) can provide one or more **[`QJSFastFn`](../api/embed/functions#QJSFastFn)** overloads typed with raw C primitives ([`QJS_FAST_BOOL`](../api/embed/functions#QJSFastType), `QJS_FAST_INT32`, `QJS_FAST_UINT32`, `QJS_FAST_INT64`, `QJS_FAST_UINT64`, `QJS_FAST_FLOAT32`, `QJS_FAST_FLOAT64`, `QJS_FAST_POINTER`, `QJS_FAST_VALUE`, `QJS_FAST_ONE_BYTE_STRING`, `QJS_FAST_OPTIONS`):

- When JIT-compiled JS calls the function with matching unboxed argument types, the JIT calls the C function pointer directly with C types—bypassing [`JSValue`](../api/values#JSValue) boxing and [`QJSHostCall`](../api/embed/functions#QJSHostCall) setup entirely.
- If arguments don't match (or `null` is passed for a pointer, or a BigInt doesn't fit in 64 bits), execution falls back transparently to the regular `cb` callback.
- Fast entries must not run JS, throw exceptions, or allocate JS objects (they may read/write raw buffer bytes).
- On Windows, fast entries are accepted at registration time but dispatched through the standard callback path.

A fast entry for the function above takes the receiver first, then the C types:

```c
static double add_fast(const JSValue *receiver, double a, double b) {
    return a + b;
}

static const uint8_t add_types[] = {
    QJS_FAST_VALUE, QJS_FAST_FLOAT64, QJS_FAST_FLOAT64,
};
static const QJSFastFn add_entry = {
    .address = (const void *)add_fast,
    .result = QJS_FAST_FLOAT64,
    .n_args = 3,
    .args = add_types,
};
static const QJSHostFn add_fn = {
    .cb = add_cb,
    .data = JS_UNDEFINED,
    .fast = &add_entry,
    .n_fast = 1,
};
```

Keep the callback: it runs in the interpreter and for all other types.

API: [Host functions](../api/embed/functions)

## Scripts, modules, and code caching

`quickjs-embed.h` provides context-independent compilation and deterministic code caching:

- **[`JS_CompileScript`](../api/embed/scripts#JS_CompileScript)** / **[`JS_RunScript`](../api/embed/scripts#JS_RunScript)** — compile a [`QJSSource`](../api/embed/scripts#QJSSource) once into context-free bytecode ([`JS_TAG_FUNCTION_BYTECODE`](../api/values#JS_TAG)) and instantiate/run it in any context of the runtime.
- **[`JS_WriteCode`](../api/embed/scripts#JS_WriteCode)** & **[`QJSCode`](../api/embed/scripts#QJSCode)** — serialize bytecode (with line numbers, without duplicating source text) and pass it back on future runs; if the source, flags, or engine build changed, `code->rejected` is set and TurboJS compiles from source automatically.
- **[`JS_CompileModule`](../api/embed/scripts#JS_CompileModule)**, **[`JS_LinkModule`](../api/embed/scripts#JS_LinkModule)**, **[`JS_EvaluateModule`](../api/embed/scripts#JS_EvaluateModule)**, **[`JS_NewSyntheticModule`](../api/embed/scripts#JS_NewSyntheticModule)** — full ES module lifecycle control, including async module graph detection ([`JS_ModuleGraphIsAsync`](../api/embed/scripts#JS_ModuleGraphIsAsync)), stalled top-level `await` diagnostics ([`JS_GetStalledAwaits`](../api/embed/scripts#JS_GetStalledAwaits)), and host-defined synthetic modules.
- **Hooks:** [`JS_SetImportHooks`](../api/embed/scripts#JS_SetImportHooks) (dynamic `import()` and `import.meta`), [`JS_SetCodegenHook`](../api/embed/scripts#JS_SetCodegenHook) (CSP-style control over `eval()` and `new Function()`), and [`JS_SetWasmCodegenHook`](../api/embed/buffers#JS_SetWasmCodegenHook).

API: [Scripts and modules](../api/embed/scripts)

## Jobs, promises, and continuation data

- **Custom job queues:** Create isolated microtask queues with [`JS_NewJobQueue`](../api/embed/jobs#JS_NewJobQueue), bind them to contexts with [`JS_SetContextJobQueue`](../api/embed/jobs#JS_SetContextJobQueue), enqueue JS functions or C callbacks ([`JS_EnqueueFunction`](../api/embed/jobs#JS_EnqueueFunction), [`JS_EnqueueCallback`](../api/embed/jobs#JS_EnqueueCallback)), and drain them via [`JS_RunJobs`](../api/embed/jobs#JS_RunJobs).
- **Continuation data:** [`JS_SetContinuationData`](../api/embed/jobs#JS_SetContinuationData) / [`JS_GetContinuationData`](../api/embed/jobs#JS_GetContinuationData) attach an arbitrary host [`JSValue`](../api/values#JSValue) that automatically propagates across `Promise` reaction jobs (useful for async context tracking like Node's `AsyncLocalStorage`).
- **Promise lifecycle hooks:** [`JS_SetContextPromiseHooks`](../api/embed/jobs#JS_SetContextPromiseHooks) (`init`, `before`, `after`, `resolve`), [`JS_SetPromiseRejectHook`](../api/embed/jobs#JS_SetPromiseRejectHook) (unhandled rejections / late handlers / double settles), and [`JS_NewPendingPromise`](../api/embed/jobs#JS_NewPendingPromise) / [`JS_SettlePromise`](../api/embed/jobs#JS_SettlePromise).

API: [Jobs, promises and errors](../api/embed/jobs)

## Weak cells, buffers, GC hooks, and cross-thread control

- **Weak cells ([`QJSWeakCell`](../api/embed/runtime#QJSWeakCell)):** Register weak references to objects or symbols ([`JS_WeakCellInit`](../api/embed/runtime#JS_WeakCellInit)) and receive a [`QJSDeathHook`](../api/embed/runtime#QJSDeathHook) callback when the target dies, with the object's first two internal fields preserved in `cell->fields` for native cleanup.
- **Thread-safe backing stores ([`QJSStore`](../api/embed/buffers#QJSStore)):** Reference-counted, cross-thread buffer ownership ([`JS_NewStore`](../api/embed/buffers#JS_NewStore), [`JS_NewArrayBufferFromStore`](../api/embed/buffers#JS_NewArrayBufferFromStore), [`JS_GetArrayBufferStore`](../api/embed/buffers#JS_GetArrayBufferStore)) for `ArrayBuffer` and `SharedArrayBuffer`, plus detach keys ([`JS_SetDetachKey`](../api/embed/buffers#JS_SetDetachKey) / [`JS_DetachWithKey`](../api/embed/buffers#JS_DetachWithKey)) and zero-safepoint inspection ([`JS_GetBufferInfo`](../api/embed/buffers#JS_GetBufferInfo), [`JS_GetViewInfo`](../api/embed/buffers#JS_GetViewInfo)).
- **GC hooks & external memory:** Subscribe to `begin`, `end`, `near_limit`, and `out_of_memory` callbacks via [`JS_SetGCHooks`](../api/embed/runtime#JS_SetGCHooks), account for off-heap buffers via [`JS_AdjustExternalMemory`](../api/embed/runtime#JS_AdjustExternalMemory), control `WeakRef` job boundaries via [`JS_SetHostEndsJobs`](../api/embed/runtime#JS_SetHostEndsJobs) / [`JS_EndJob`](../api/embed/runtime#JS_EndJob), and release unused pages via [`JS_ReleaseSpareMemory`](../api/embed/runtime#JS_ReleaseSpareMemory).
- **Cross-thread interrupts and termination:** Safely interrupt a running runtime from another thread ([`JS_RequestInterrupt`](../api/embed/runtime#JS_RequestInterrupt)) or raise an uncatchable termination ([`JS_TerminateExecution`](../api/embed/runtime#JS_TerminateExecution), [`JS_IsTerminating`](../api/embed/runtime#JS_IsTerminating), [`JS_CancelTerminate`](../api/embed/runtime#JS_CancelTerminate), [`JS_EndTermination`](../api/embed/runtime#JS_EndTermination)), waking `Atomics.wait` automatically.
- **Context global reuse:** [`JS_NewContextWithGlobal`](../api/embed/runtime#JS_NewContextWithGlobal), [`JS_DetachGlobalObject`](../api/embed/runtime#JS_DetachGlobalObject), and [`JS_NewContextReusingGlobal`](../api/embed/runtime#JS_NewContextReusingGlobal) support browser-style WindowProxy / detached global reattachment.

API: [Contexts, threads and memory](../api/embed/runtime), [Buffers and WebAssembly](../api/embed/buffers)
