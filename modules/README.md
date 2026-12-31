# Optional Modules

Everything in `modules/` is an optional add-on built on top of `quickjs.h`. Every module is off by default and adds nothing to your build unless you explicitly turn it on.

| Directory | Description | CMake option | Target |
|---|---|---|---|
| [`intl`](intl/README.md) | `Intl` (ECMA-402) using system ICU/Foundation/`android.icu` or bundled ICU data | `QJS_INTL=system`, `mini`, or `compressed` | `qjs_intl` |
| [`text-encoding`](text-encoding/README.md) | WHATWG `TextEncoder` and `TextDecoder` | `QJS_BUILD_TEXT_ENCODING=ON` | `qjs_text_encoding` |
| [`cdp`](cdp/README.md) | Chrome DevTools Protocol agent for interactive debugging and profiling | `QJS_BUILD_CDP=ON` | `qjs_cdp` |
| [`napi`](napi/README.md) | Node-API C ABI for statically linked Node addons | `QJS_BUILD_NAPI=ON` | `qjs_napi` |

When enabled via the top-level CMake options, `Intl` and `text-encoding` are also wired into the `qjs` CLI and `run-test262`.

## Using a module in your own CMake build

You can include an individual module directory directly after adding the engine:

```cmake
add_subdirectory(turbojs/modules/cdp)
target_link_libraries(app PRIVATE qjs_cdp)
```

Each module links against the `qjs` (or `quickjs`) target automatically. If your build exposes the engine under a different target name, set `QJS_ENGINE_TARGET` before calling `add_subdirectory`.

## Running module tests

```bash
cmake -B build -DQJS_BUILD_MODULE_TESTS=ON -DQJS_BUILD_TOOLS=ON \
  -DQJS_INTL=system -DQJS_BUILD_TEXT_ENCODING=ON -DQJS_BUILD_CDP=ON -DQJS_BUILD_NAPI=ON
cmake --build build
ctest --test-dir build
```

`.github/ci/check.sh modules` runs the same test set, and `modules-asan` runs it under AddressSanitizer. To test `QJS_INTL=compressed` (bundled compressed ICU data), fetch the ICU sources with `modules/intl/icu/get-icu.sh` and pass the directory as `QJS_INTL_ICU_DIR`.

## Code formatting

The `.clang-format` file in this directory applies only to the optional modules, not to the core engine. Vendored Node headers and third-party files are kept unmodified.
