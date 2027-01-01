# Supported platforms

The register VM, the JIT, ahead-of-time compilation and WebAssembly run on 64-bit x86-64 and arm64 and need Clang. On everything else, the stack VM runs the same JavaScript with any C11 compiler. This page shows what works where. [Building](../guide/building) has the commands.

## Platform and feature matrix

| Platform | Architectures | Compiler | Portable stack VM | Register VM & JIT | AOT-only (`QJS_JIT_AHEAD`) | Generational nursery | Wasm guard pages |
|---|---|---|---|---|---|---|---|
| **Linux** (glibc / musl) | x86-64, arm64 *(others: stack VM)* | Clang 19.1+ (JIT/embed) or GCC | Yes | Yes (x86-64, arm64) | Yes | Yes (64-bit) | Yes (`ON` by default) |
| **macOS** (>= 11) | arm64, x86-64 | Clang 19.1+ or a recent Xcode | Yes | Yes (optimizing JIT; no baseline tier) | Yes | Yes | Yes (`ON` by default) |
| **iOS / tvOS / watchOS / visionOS** | arm64 | AppleClang | Yes | Simulator only | **Yes** (recommended for devices) | Yes | No (`OFF` by default; bounds checks emitted) |
| **Android** (API 24+) | arm64, x86-64 *(32-bit: stack VM)* | NDK r29+ for register VM and JIT | Yes | Yes (x86-64, arm64) | Yes | Yes (64-bit) | Yes (`ON` by default) |
| **Windows** (>= Win 7*) | x86-64 *(others: stack VM)* | Clang 19.1+ (`clang`, not `clang-cl`) for JIT; MSVC 2022+ / MinGW-w64 for stack VM | Yes | Yes (x86-64 only) | Yes (linking only; training unsupported) | No | Yes (VEH, `ON` by default) |
| **FreeBSD / OpenBSD / NetBSD** | x86-64, arm64 *(limited testing)* | Clang or GCC | Yes | Clang x86-64 / arm64 | Yes | Yes (64-bit) | `OFF` by default |
| **WASI / Emscripten** | wasm32 | Clang / emcc | Yes | No | No | No | N/A |

\* Windows 7 is end-of-life and maintained on a best-effort basis so long as it does not block modern features.

## Compiler requirements at a glance

- **Portable stack VM:** Any C11 compiler with `<stdatomic.h>` (GCC, Clang, AppleClang, MSVC 2022+, MinGW-w64).
- **Register VM & JIT (`-DQJS_JIT=ON`):** Clang with the attributes `musttail` and `preserve_none`, for **x86-64** or **arm64**. That is Clang 19.1 or later, the Android NDK r29 or later, or a recent Xcode.
  - On **Windows**, use Clang with the GNU-style driver (`-DCMAKE_C_COMPILER=clang`). `clang-cl` and `cl.exe` are not supported for JIT builds.
  - On **Apple device targets (iOS/tvOS/watchOS/visionOS)**, combine `-DQJS_JIT=ON` with `-DQJS_JIT_AHEAD=ON`; apps cannot map writable+executable pages on-device.
- **Deep embedding (`-DQJS_EMBED=ON`):** The same Clang. On a **32-bit** target, or with `-DQJS_REGVM=OFF`, it runs on the stack VM.
- **Optional modules:** `QJS_INTL` needs a **C++20** compiler, and **Node.js** while building. `QJS_BUILD_TEXT_ENCODING` needs C++17. `modules/cdp` and `modules/napi` are plain C; only their tests are C++.

## Feature notes by platform

- **Android 11 and later:** An app with values of 64 bits needs a line in its manifest, see [Android](../api/#android).
- **Standard library:** Some functions of `qjs:os` are missing on Windows, WASI, tvOS and watchOS. See [Availability](./stdlib#availability).

- **Baseline JIT tier (`QJS_JIT_BASELINE`):** Built by default on native Linux, Android, and Windows x86-64 builds. Automatically omitted on Apple platforms, cross-compilations, and `QJS_JIT_AHEAD=ON` builds (those use the register interpreter + optimizing JIT or linked AOT code).
- **JavaScript AOT training:** Recording training runs ([`JS_StartJITTraining`](../api/jit#JS_StartJITTraining) / [`JS_WriteJITCode`](../api/jit#JS_WriteJITCode)) works on Linux and macOS (and matching arm64/x86-64 hosts) and is not currently supported on Windows.
- **WebAssembly code cache:** [`JS_SetWasmCacheDir`](../api/wasm#JS_SetWasmCacheDir) works on Unix-like systems; on Windows use [`JS_SetWasmCache`](../api/wasm#JS_SetWasmCache) with functions of your own.
- **Big-endian systems:** Supported by the stack VM after regenerating bundled bytecode with `make codegen`. See [Building](../guide/building#big-endian-targets).
