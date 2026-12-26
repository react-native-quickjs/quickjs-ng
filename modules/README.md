# Modules

What a program may want besides the engine. Each module needs `quickjs.h` and nothing else, is off by default, and adds nothing to a build without it.

| Folder | What | CMake option | Target |
|---|---|---|---|
| [`intl`](intl/README.md) | `Intl` (ECMA-402), with the languages of the system or its own | `QJS_INTL=system`, `mini` or `compressed` | `qjs_intl` |
| [`text-encoding`](text-encoding/README.md) | `TextEncoder` and `TextDecoder` | `QJS_BUILD_TEXT_ENCODING=ON` | `qjs_text_encoding` |
| [`cdp`](cdp/README.md) | the Chrome DevTools Protocol, for a debugger | `QJS_BUILD_CDP=ON` | `qjs_cdp` |
| [`napi`](napi/README.md) | Node-API, for addons written for Node | `QJS_BUILD_NAPI=ON` | `qjs_napi` |

With the options, `Intl` and the text encodings are in `qjs` and `run-test262` too.

## In a program with its own build

A module's folder can be added alone, after the engine:

```cmake
add_subdirectory(quickjs-ng/modules/cdp)
target_link_libraries(app PRIVATE qjs_cdp)
```

It links the engine's target, `qjs` or `quickjs`; for another name set `QJS_ENGINE_TARGET`.

## Tests

```sh
cmake -B build -DQJS_BUILD_MODULE_TESTS=ON -DQJS_BUILD_TOOLS=ON \
  -DQJS_INTL=system -DQJS_BUILD_TEXT_ENCODING=ON -DQJS_BUILD_CDP=ON -DQJS_BUILD_NAPI=ON
cmake --build build
ctest --test-dir build
```

`.github/ci/check.sh modules` does the same, and `modules-asan` with sanitizers. `intl-compressed` also tests the languages in the program; it needs the
source of ICU in `QJS_INTL_ICU_DIR` (`intl/icu/get-icu.sh` fetches it).

## Style

`.clang-format` here is for the modules only; the engine has none. Node's headers and the code of others are left as they came.
