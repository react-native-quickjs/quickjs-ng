# Node-API (`modules/napi`)

Node-API (N-API) implemented over TurboJS. Unlike `Intl` or `text-encoding`, this module installs no JavaScript globals—it provides a standard **C ABI and verbatim Node headers** so third-party C/C++ Node-API addons can compile from source and run inside a TurboJS application.

## Layout

```text
include/                  Public contract
  js_native_api.h         \
  js_native_api_types.h    | Verbatim Node 27.0 headers (do not modify)
  node_api.h               |
  node_api_types.h        /
  qjs_napi.h              TurboJS embedder lifecycle & event-loop host API
cpp/                      Private implementation (never include from consumers)
  vendor/quickjs-api.c    Forked Node-API implementation over QuickJS
  qjs_napi_ext.inc        TurboJS extensions & host integration
  compat/                 Engine-compatibility shims
consumer-test/            Contract verification test (proves addons never see quickjs.h)
```

## Integrating via CMake

```cmake
add_subdirectory("${TURBOJS_DIR}/modules/napi" qjs_napi_build)

# Third-party addon: only links qjs_napi and includes <node_api.h>
add_library(my_addon STATIC my_addon.c)
target_link_libraries(my_addon PRIVATE qjs_napi)
```

`qjs_napi` exports `modules/napi/include` as its public include directory, so addon code never needs manual `-I` paths and never sees `quickjs.h`. This contract is enforced by CTest target `napi_consumer_contract`:

```bash
cmake -B build -DQJS_BUILD_NAPI=ON -DQJS_BUILD_MODULE_TESTS=ON
cmake --build build
ctest --test-dir build -R napi
```

## Static linking vs. prebuilt `.node` binaries

Prebuilt `.node` shared libraries from npm are built against desktop Node/V8 and cannot be used here (and iOS disallows dynamically loading executable code outside the app bundle anyway). Compile addons from source and link them statically into your binary, then invoke `napi_register_module_v1` directly:

```c
extern napi_value napi_register_module_v1(napi_env env, napi_value exports);

napi_value exports;
napi_create_object(env, &exports);
napi_value mod = napi_register_module_v1(env, exports);
/* expose `mod` to JS or return it from your app's module loader */
```

If you statically link more than one addon into the same binary, compile each with a distinct `NAPI_MODULE_INITIALIZER_BASE` (or wrap its initializer) to avoid `napi_register_module_v1` symbol collisions.

To attach Node-API to an existing `JSContext` with async-work and thread-safe-function support, use `qjs_create_napi_env_for_context(env, ctx, &host)` with a `qjs_napi_host` callback table. See [qjs_napi.h](include/qjs_napi.h) and [docs/modules/napi.md](../../docs/modules/napi.md) for full details on lifecycle ordering, `qjs_execute_pending_jobs`, and `qjs_napi_run_deferred_finalizers`.

## Versioning and conformance

- `napi_get_version` reports `QJS_NODE_API_SUPPORTED_VERSION_MAX = 10` (matching Node 27.0's headers).
- Addons compile at `NAPI_VERSION = 8` by default unless they define a higher version.
- `qjs_napi` itself is compiled with `NAPI_EXPERIMENTAL` so all declared symbols are exported; addons should only define `NAPI_EXPERIMENTAL` if they intentionally opt into experimental APIs.
- `node_api_get_module_file_name` is intentionally omitted because statically linked addons have no `.node` file path.
- **Note on conformance:** The version constant reflects the declared header surface, not 100% pass rate on Node's full `test/js-native-api` suite (as of 2026-07-26, 13 of 52 runnable Node drivers pass).
