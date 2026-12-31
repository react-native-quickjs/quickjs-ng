# Node-API (`modules/napi`)

`modules/napi` implements Node.js's **Node-API** (N-API) C ABI on top of TurboJS. Unlike `Intl` or `text-encoding`, it does not install any JavaScript global—instead it exports standard Node-API headers (`node_api.h`, `js_native_api.h`) and an embedder lifecycle API (`qjs_napi.h`) so third-party C/C++ Node-API addons can compile and run inside a TurboJS application.

## The header contract

`modules/napi` keeps a strict boundary between **addon code** and **embedder code**:

- **Addons** include **only** `<node_api.h>` (or `<js_native_api.h>`). They never see `quickjs.h`, `qjs_napi.h`, or any internal file under `modules/napi/cpp/`. The headers in `modules/napi/include/` are copied verbatim from Node 27.0 so addon source compiles identically to Node.
- **Embedders** include `<qjs_napi.h>` to create or attach a `napi_env`, register addons, pump pending microtasks, and wire event-loop callbacks.

```cmake
add_subdirectory(third_party/turbojs/modules/napi)

# Third-party addon: only needs qjs_napi, no extra -I flags, never sees quickjs.h
add_library(my_addon STATIC my_addon.c)
target_link_libraries(my_addon PRIVATE qjs_napi)

# Your host application
add_executable(my_app main.c)
target_link_libraries(my_app PRIVATE my_addon qjs_napi)
```

This contract is enforced continuously by CTest (`napi_consumer_contract` in `modules/napi/consumer-test/`).

## Static linking vs. `.node` binaries

Prebuilt `.node` shared libraries from npm **cannot** be loaded into TurboJS—they are compiled against Node's desktop V8 runtime and cannot be loaded dynamically on mobile platforms like iOS anyway.

Instead, the primary model is **compiling addons from source and linking them statically into your app**, invoking the addon's initializer directly:

```c
#include <node_api.h>
#include <qjs_napi.h>

extern napi_value napi_register_module_v1(napi_env env, napi_value exports);

int main(void) {
    napi_runtime rt = NULL;
    napi_env env = NULL;
    qjs_create_runtime(&rt);
    qjs_create_napi_env(&env, rt);

    napi_handle_scope scope;
    napi_open_handle_scope(env, &scope);

    napi_value exports, mod, global;
    napi_create_object(env, &exports);
    mod = napi_register_module_v1(env, exports);

    /* Expose the addon to JS (or return it from your own require() loader) */
    napi_get_global(env, &global);
    napi_set_named_property(env, global, "myAddon", mod);

    napi_value src, res;
    napi_create_string_utf8(env, "myAddon.add(40, 2)", NAPI_AUTO_LENGTH, &src);
    qjs_execute_script(env, src, "app.js", &res);

    /* Drain microtasks and deferred finalizers between host tasks */
    qjs_execute_pending_jobs(env);
    qjs_napi_run_deferred_finalizers(env);

    napi_close_handle_scope(env, scope);
    qjs_free_napi_env(env);
    qjs_free_runtime(rt);
    return 0;
}
```

::: warning Linking multiple static addons
Each addon using `NAPI_MODULE(...)` exports `napi_register_module_v1` by default, which causes a duplicate-symbol link error if you statically link more than one addon into the same binary. Compile each addon with a unique `NAPI_MODULE_INITIALIZER_BASE` (or wrap its init function) so each exposes a distinct symbol.
:::

On desktop platforms where dynamic loading is permitted and you have compiled a shared addon specifically against TurboJS's `qjs_napi`, `qjs_napi_load_module(env, path, &result)` is also available (`dlopen` on Unix, `LoadLibraryExW` on Windows).

## Attaching to an existing `JSContext` & event-loop hooks

If your application already owns a [`JSRuntime`](../api/runtime#JSRuntime) and [`JSContext`](../api/context#JSContext) (for example, a React Native / JSI host or a custom runtime), attach a `napi_env` directly to that context and provide a `qjs_napi_host` callback table:

```c
qjs_napi_host host = {
    .post_work = my_post_work,           /* worker-thread execution + JS-thread completion */
    .cancel_work = my_cancel_work,       /* cancel queued async work */
    .post_task = my_post_task,           /* post callback to JS thread from any thread */
    .data = my_event_loop,               /* opaque pointer passed as loop_data */
    .uv_loop = NULL,                     /* optional: returned by napi_get_uv_event_loop */
    .fatal_exception = my_fatal_handler, /* optional: default prints and aborts */
    .ref_loop = my_ref_loop,             /* optional: keep loop alive while TSFN is ref'd */
    .unref_loop = my_unref_loop,
};

napi_env env = NULL;
qjs_create_napi_env_for_context(&env, existing_ctx, &host);
```

- **Lifetime:** `host` must stay valid until the environment is freed.
- **One env per runtime:** `qjs_create_napi_env_for_context` installs no globals and leaves the context's opaque slots untouched.
- **Event-loop integration:** `post_work` / `cancel_work` power `napi_queue_async_work` and `napi_cancel_async_work`; `post_task` powers `napi_threadsafe_function` calls from background threads. Leaving any hook `NULL` makes only the APIs that depend on it return `napi_generic_failure`.
- **Teardown order:** Always call `qjs_free_napi_env(env)` **before** calling [`JS_FreeContext`](../api/context#JS_FreeContext) / `qjs_free_runtime`. That runs cleanup hooks, finalizes thread-safe functions, and flushes pending finalizers while the runtime is still alive.

## Microtasks, deferred finalizers, and threads

- **Explicit microtask draining:** `qjs_execute_script` and native calls do **not** drain the Promise job queue automatically. Call `qjs_execute_pending_jobs(env)` when control returns to your host event loop.
- **Deferred finalizers:** Node-API finalizers may execute JavaScript and therefore cannot run directly inside TurboJS's GC pass. Call `qjs_napi_run_deferred_finalizers(env)` at safe host boundaries (after tasks or top-level addon calls).
- **Thread affinity:** A `napi_env` belongs to the thread that created it. If you migrate execution across OS threads/fibers (without concurrent access), call `qjs_update_stack_top(env)`.

## Convenience helpers (`jsr_*`)

`qjs_napi.h` includes four non-standard helpers prefixed with `jsr_` (keeping the `napi_` namespace clean for Node):

- `jsr_create_syntax_error` — prefer standard `node_api_create_syntax_error` (`NAPI_VERSION >= 9`).
- `jsr_create_uint64` — fast `uint64_t` creation helper (portable alternative: `napi_create_bigint_words`).
- `jsr_has_own_named_property` — checks own named property without allocating a temporary `napi_value` key.
- `jsr_is_float` — reports whether the underlying engine representation is floating-point (engine-internal, not an ECMAScript integer test).

Deprecated `napi_*` aliases for these four exist for older callers; define `QJS_SILENCE_DEPRECATED_NAPI_EXTENSIONS` only temporarily while migrating.

## C API (`qjs_napi.h`)

All functions return a `napi_status`: `napi_ok`, or the reason of the failure. If JavaScript threw an error, take it with `napi_get_and_clear_last_exception()`.

### Runtime and environment

#### `qjs_create_runtime(&runtime)`
Creates a runtime for one or more environments.

#### `qjs_free_runtime(runtime)`
Frees it. Free its environments first.

#### `qjs_create_napi_env(&env, runtime)`
Creates a context and a `napi_env` for it. This is what an addon receives.

#### `qjs_create_napi_env_for_context(&env, context, host)`
Creates a `napi_env` for a [`JSContext`](../api/context#JSContext) you already have. `host` can be `NULL` and must live longer than the environment. Fails with `napi_generic_failure` if the runtime already has an environment.

#### `qjs_free_napi_env(env)`
Runs the cleanup hooks and finalizers and frees the environment. A context you made yourself stays yours.

### Running code

#### `qjs_execute_script(env, script, file, &result)`
Evaluates a string as a classic script. `file` is the name in stack traces.

#### `qjs_run_bytecode(env, buf, buf_len, file, &result)`
Runs bytecode. It must come from the same build of the engine.

#### `qjs_execute_pending_jobs(env)`
Runs promise jobs until there are none left.

#### `qjs_napi_run_deferred_finalizers(env)`
Runs the finalizers that waited because the garbage collector was working.

### Addons

#### `qjs_napi_load_module(env, path, &result)`
Loads an addon from a shared library and returns its exports. Needs an open handle scope.

#### `qjs_napi_get_last_registered_module()`
Returns the module last passed to the old function `napi_module_register()`, or `NULL`.

### Garbage collection and threads

#### `qjs_runtime_before_gc_callback(env, cb, data)` / `qjs_runtime_after_gc_callback(env, cb, data)`
Set a function that is called before or after a garbage collection.

#### `qjs_collect_garbage(env)`
Runs a full collection. It is meant for tests.

#### `qjs_update_stack_top(env)`
Call it when another thread or fiber starts to use the environment. It corresponds to [`JS_UpdateStackTop()`](../api/runtime#JS_UpdateStackTop).

## Versioning and current conformance

- `napi_get_version` reports `QJS_NODE_API_SUPPORTED_VERSION_MAX = 10` (matching Node 27.0's headers).
- Addons that do not specify `NAPI_VERSION` compile against version `8` by default.
- `node_api_get_module_file_name` is intentionally omitted because statically linked addons have no `.node` file path.
- Note that the version constant reflects the **declared header surface**, not 100% conformance with Node's full `test/js-native-api` suite—check [modules/napi/README.md](https://github.com/streetwriters/turbojs/blob/develop/modules/napi/README.md) for the current pass status before assuming a specific edge-case behavior.

## Building and testing

```bash
cmake -B build -DQJS_BUILD_NAPI=ON -DQJS_BUILD_MODULE_TESTS=ON
cmake --build build
ctest --test-dir build -R napi
```
