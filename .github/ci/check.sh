#!/bin/bash
# check.sh [CONFIGURATION...]: builds the engine in each configuration, several at a time, and then runs the tests that apply to each. Without
# arguments: those of this system. CC: the compiler. OPTIONS: more for cmake, as in OPTIONS=-DQJS_HEAD8=ON. The builds are in build-ci/ (or $BUILD_DIR); ccache is used where there is one.
cd "$(dirname "$0")/../.." || exit 2
out=${BUILD_DIR:-$PWD/build-ci}; bad=0; sys=$(uname -s); ulimit -c 0 2>/dev/null
jobs=$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)
more="-ferror-limit=0"      # every error of a file, for systems that are only seen here
regvm="-DQJS_REGVM=1 -DQJS_NAN_BOXING64=1 -DQJS_AOT=1"
case $sys in MINGW*|MSYS*) exe=.exe; o2="-O2 -D_DLL -D_MT -Xclang --dependent-lib=msvcrt";; *) exe=; o2=-O2;; esac      # there the flags of a release name the C library too
command -v ccache > /dev/null && export CMAKE_C_COMPILER_LAUNCHER=ccache CMAKE_CXX_COMPILER_LAUNCHER=ccache
command -v ninja > /dev/null && export CMAKE_GENERATOR=Ninja

fail() { echo "  FAIL  $1"; [ -z "$GITHUB_ACTIONS" ] || echo "::error::$name: $1"; bad=1; }
run() { # WHAT COMMAND...: one test; the end of its output and what failed are shown when it fails
    local what=$1 t=$SECONDS; shift
    if "$@" > "$b/test.log" 2>&1; then echo "  ok    $what ($((SECONDS - t)) s)"; else fail "$what"; tail -n ${TAIL:-40} "$b/test.log"; grep -a -A5 "^FAIL" "$b/test.log" | head -60; fi
}
basic() { # with arguments for the engine tests: for a build whose error texts are others
    run "engine tests" "$b/run-test262$exe" -c tests.conf "$@"
    run "API" "$b/api-test$exe"
    # the runtimes of all threads get few chunks for their nurseries, and from their first object on
    run "API, no room for nurseries" env QJS_Y_RANGE=6 QJS_Y_AFTER=0 "$b/api-test$exe"
    # every runtime's table of roots has cells of its own only, and none is missing
    run "API, roots of the nurseries" env QJS_Y_CHECK=1 QJS_Y_AFTER=0 "$b/api-test$exe"
    run "regular expressions" "$b/lre-test$exe"
    run "memory target" memory_target
    # in one region, and no request to the system from the VM for small devices; objects with headers of 8 bytes have pages from the system
    case $name$OPTIONS in *QJS_HEAD8=ON*) run "fixed memory" "$b/fixed-memory-test$exe" 4096;; stack|stack-gcc|stack-options) run "fixed memory" "$b/fixed-memory-test$exe" 1024 none;; *) run "fixed memory" "$b/fixed-memory-test$exe" 4096;; esac
    # texts that are moved to a store and back: under pressure, and with QJS_ENV_VARS each at every occasion
    run "large strings in a store" env QJS_LARGE_ALL=1 "$b/qjs$exe" --memory-target 3000000 --large-store 4096 tests/large-strings.js
    run "waits of threads" "$b/qjs$exe" tests/atomics-wait-async.js
    [ $# != 0 ] || run "console" env TMPDIR="$b" sh tests/console.sh "$b/qjs$exe"
}
# each way to collect on its own
memory_target() { printf '%s\n' 0 1 2 3 4 | xargs -P 5 -I{} "$b/memory-target-test$exe" {}; }
modules() {
    ctest --test-dir "$b" --output-on-failure -j "$jobs" --timeout 600 && return
    # a crash that is only seen on macOS: where it is. The test that crashed is the last one named
    if [ "$sys" = Darwin ] && grep -q "cdp-test" "$b/Testing/Temporary/LastTestsFailed.log"; then
        for i in 1 2 3 4 5 6; do
            lldb -b -o run -k "bt all" -k "register read" -k "disassemble -p" -k quit -- "$b/cdp-test" > "$b/lldb.log" 2>&1
            grep -q "stop reason = [^b]" "$b/lldb.log" && { grep -v "^CDP" "$b/lldb.log" | tail -n 130; break; }
        done
    fi
    return 1
}
saved() { TMPDIR=$b JOBS=$jobs bash tests/jit/saved.sh "$b/qjs" > "$b/saved.log" 2>&1; cat "$b/saved.log"; grep -q "^saved code" "$b/saved.log" && ! grep -q "^FAIL" "$b/saved.log"; }
linked() {
    local objs cpu=x64; case $(uname -m) in aarch64|arm64) cpu=arm64;; esac
    objs="$(find "$b/CMakeFiles/qjs_exe.dir" -name '*.o' | tr '\n' ' ') $b/libqjs-libc.a $b/libqjs.a"
    TMPDIR=$b bash tests/jit/linked.sh "$b/qjs" "$objs" && TMPDIR=$b GUARD=--guard sh tests/wasm/linked.sh "$b/qjs" "$b/qjswasmc-$cpu" "$objs"
}
build() { # CONFIGURATION
    local flags="$regvm" target= asan="-DQJS_ENV_VARS=ON -DCMAKE_C_FLAGS_RELEASE= -DQJS_ENABLE_ASAN=ON -DQJS_ENABLE_UBSAN=ON"
    local extras="-DQJS_INTL=system -DQJS_BUILD_TEXT_ENCODING=ON -DQJS_BUILD_CDP=ON -DQJS_BUILD_NAPI=ON -DQJS_BUILD_TOOLS=ON -DQJS_BUILD_MODULE_TESTS=ON"
    case $1 in
        stack) flags=; set -- -DQJS_REGVM=OFF;;
        # the other compiler: like clang for Windows it works out the arguments of a call from the last to the first
        stack-gcc) flags=; more=; set -- -DQJS_REGVM=OFF -DQJS_ENV_VARS=ON -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++;;
        # values of one word, no debugger, no inline caches, the library with the standard modules in it
        stack-options) flags="-DQJS_NAN_BOXING64=1 -DJS_ENABLE_DEBUGGER=0 -DJS_ENABLE_IC=0"; set -- -DQJS_REGVM=OFF -DQJS_BUILD_LIBC=ON;;
        # with sanitizers most of the time goes into compiling, so these are optimized less
        stack-asan) flags="-O1 -g1"; set -- -DQJS_REGVM=OFF $asan;;
        # what a build has when nothing is said: the register VM, values of one word, no compilers
        register) flags=; set --;;
        # the only one with sanitizers that keeps the arenas: it checks their own code, the others see a small block that is used after it was freed
        register-asan) flags="$regvm -O1 -g1 -DQJS_ASAN_ARENAS"; set -- $asan;;
        # every request for memory fails in turn (tests/alloc-fail)
        alloc-fail) target=alloc-fail; flags="$regvm -O1 -g1"; set -- -DCMAKE_C_FLAGS_RELEASE= -DQJS_FAIL_ALLOC=ON -DQJS_ENV_VARS=ON -DQJS_JIT=ON -DQJS_JIT_DEBUG=ON -DQJS_WASM=ON;;
        alloc-fail-stack) target=alloc-fail; flags="-O1 -g1"; set -- -DCMAKE_C_FLAGS_RELEASE= -DQJS_FAIL_ALLOC=ON -DQJS_REGVM=OFF;;
        alloc-fail-asan) target=alloc-fail; flags="$regvm -O1 -g1"; set -- $asan -DQJS_FAIL_ALLOC=ON;;
        alloc-fail-embed) target=alloc-fail; flags="$regvm -O1 -g1"; set -- -DCMAKE_C_FLAGS_RELEASE= -DQJS_FAIL_ALLOC=ON -DQJS_EMBED=ON;;
        # the compilers and their code over checked memory; the locals are left out, clang cannot do that for the threaded interpreter
        jit-asan) flags="$regvm -O1 -g1 -Xclang -mllvm -Xclang -asan-stack=0"; set -- -DCMAKE_C_FLAGS_RELEASE= -DQJS_ENABLE_ASAN=ON -DQJS_JIT=ON -DQJS_JIT_DEBUG=ON -DQJS_WASM=ON;;
        # values of two words, with the debugger
        register-plain) flags=; set -- -DQJS_REGVM=ON -DQJS_NAN_BOXING64=OFF;;
        # the compilers as a program ships them; the variables of the environment are for the tests
        jit) set -- -DQJS_JIT=ON -DQJS_WASM=ON -DQJS_ENV_VARS=ON;;
        # assertions, the verifier, forced exits and all of WebAssembly
        jit-checks) set -- "-DCMAKE_C_FLAGS_RELEASE=$o2" -DQJS_JIT=ON -DQJS_JIT_DEBUG=ON -DQJS_WASM=ON -DQJS_WASM_GC=ON;;
        # as on Windows, C functions are called through the routine that changes the calling convention
        jit-host) flags="$regvm -DQJS_JIT_TEST_HOST=1"; set -- -DCMAKE_C_FLAGS_RELEASE=-O2 -DQJS_JIT=ON -DQJS_JIT_DEBUG=ON -DQJS_WASM=ON -DQJS_WASM_GC=ON;;
        jit-minimal) set -- -DQJS_JIT=ON -DQJS_JIT_BASELINE=OFF -DQJS_WASM=ON -DQJS_WASM_SIMD=OFF -DQJS_WASM_GUARD=OFF;;
        # with the interface for hosts such as a browser or a server (quickjs-embed.h)
        embed) set -- -DQJS_ENV_VARS=ON -DQJS_EMBED=ON -DQJS_JIT=ON -DQJS_JIT_DEBUG=ON -DQJS_WASM=ON;;
        # the interface for hosts without the debugger or the compilers
        embed-minimal) flags="$regvm -DJS_ENABLE_DEBUGGER=0"; set -- -DQJS_ENV_VARS=ON -DQJS_EMBED=ON;;
        # the same with the stack VM and values of two words, as systems of 32 bits have it
        embed-stack) flags="-DJS_ENABLE_DEBUGGER=0"; set -- -DQJS_ENV_VARS=ON -DQJS_EMBED=ON -DQJS_REGVM=OFF;;
        embed-asan) flags="$regvm -O1 -g1"; set -- $asan -DQJS_EMBED=ON;;
        # only code compiled beforehand, as an app has it where the system allows no other
        ahead) set -- -DQJS_JIT=ON -DQJS_JIT_AHEAD=ON -DQJS_WASM=ON;;
        # all modules interpreted, by an engine without the JIT
        wasm-only) set -- -DQJS_JIT_AHEAD=ON -DQJS_WASM=ON -DQJS_WASM_GC=ON;;
        # with the statistics and the switches that the collector's own tests need, and with compiled code, which holds and stores objects too
        collector) target="all gc-run"; set -- -DCMAKE_C_FLAGS_RELEASE=-O2 -DQJS_ENV_VARS=ON -DQJS_EMBED=ON -DQJS_JIT=ON -DQJS_JIT_DEBUG=ON -DQJS_WASM=ON -DQJS_GC_TRACE=ON;;
        # what is in the nursery is not checked: its cells are not blocks of the allocator
        collector-asan) target="all gc-run"; flags="$regvm -O1 -g1 -Xclang -mllvm -Xclang -asan-stack=0"; set -- $asan -DQJS_EMBED=ON -DQJS_JIT=ON -DQJS_JIT_DEBUG=ON -DQJS_WASM=ON -DQJS_GC_TRACE=ON;;
        android) target=qjs; set -- "-DCMAKE_TOOLCHAIN_FILE=${ANDROID_NDK_LATEST_HOME:-$ANDROID_NDK_HOME}/build/cmake/android.toolchain.cmake" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-24 -DQJS_JIT=ON -DQJS_WASM=ON;;
        # the 32-bit phones: the stack VM
        android-32) target=qjs; flags=; set -- "-DCMAKE_TOOLCHAIN_FILE=${ANDROID_NDK_LATEST_HOME:-$ANDROID_NDK_HOME}/build/cmake/android.toolchain.cmake" -DANDROID_ABI=armeabi-v7a -DANDROID_PLATFORM=android-24;;
        # Intl, the text encodings, the debugger and its protocol, Node-API, the programs of bench/ and tools/, and their tests
        modules) flags=; set -- $extras -DQJS_JIT=ON -DQJS_ENV_VARS=ON;;
        modules-asan) flags="-O1 -g1"; set -- $extras -DQJS_REGVM=OFF $asan;;
        # with all languages in the program: ICU's source comes from QJS_INTL_ICU_DIR (modules/intl/icu/get-icu.sh)
        intl-compressed) flags=; set -- $extras -DQJS_INTL=compressed "-DQJS_INTL_ICU_DIR=$QJS_INTL_ICU_DIR";;
        # is only compiled: the Kotlin half and the app are not here
        modules-android) target="qjs_intl qjs_text_encoding qjs_cdp qjs_napi"; flags=; set -- $extras -DQJS_BUILD_MODULE_TESTS=OFF "-DCMAKE_TOOLCHAIN_FILE=${ANDROID_NDK_LATEST_HOME:-$ANDROID_NDK_HOME}/build/cmake/android.toolchain.cmake" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-24;;
        ios) target=qjs; set -- -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_ARCHITECTURES=arm64 -DQJS_JIT=ON -DQJS_JIT_AHEAD=ON -DQJS_WASM=ON;;
        *) echo "no configuration $1"; return 1;;
    esac
    cmake -B "$b" -DCMAKE_BUILD_TYPE=Release "-DCMAKE_C_FLAGS=$flags $more" "$@" $OPTIONS && cmake --build "$b" -j 2 ${target:+--target $target}
}
if [ "$1" = --build ]; then
    name=$2; b=$out/$name; mkdir -p "$b"; rm -f "$b/built"; t=$SECONDS
    build "$name" > "$b/build.log" 2>&1 && echo "built in $((SECONDS - t)) s" > "$b/built"
    exit 0
fi
if [ $# = 0 ]; then
    case $sys-$(uname -m) in
        Linux-x86_64) set -- stack stack-gcc stack-asan register-asan jit jit-asan jit-checks jit-host ahead wasm-only embed embed-asan embed-minimal embed-stack collector collector-asan android android-32 modules modules-asan modules-android;;
        Linux-*) set -- stack-options register register-plain jit jit-checks jit-minimal modules;;
        Darwin-*) set -- stack register jit jit-checks embed-minimal collector ios modules;;
        MINGW*-x86_64|MSYS*-x86_64) set -- stack register jit jit-checks;;
        *) set -- stack register;;
    esac
fi
printf '%s\n' "$@" | xargs -P "$jobs" -I{} bash "$0" --build {}
echo "all builds: $SECONDS s"
for name in "$@"; do
    b=$out/$name; echo "== $name"
    [ -f "$b/built" ] || { fail build; grep -E "error:|undefined symbol|unresolved|Error at" "$b/build.log" | sort -u | head -60; tail -25 "$b/build.log"; continue; }
    echo "  $(cat "$b/built")"
    case $name in
        android|android-32|ios|modules-android) ;;
        modules*|intl-*)
            TAIL=180 run "modules" modules
            run "profiles" env TMPDIR="$b" sh tests/profiles.sh "$b/qjs$exe";;
        alloc-fail*)
            step=1; case $name in *asan) step=5;; esac
            for f in tests/alloc-fail/scripts/*.js; do
                case $f in */compile.js|*/collect.js|*/hot.js) n=$((step * 100));; *) n=$step;; esac     # those make many more
                run "$(basename "$f"), every request for memory fails (one of $n)" env ASAN_OPTIONS=detect_leaks=0 QJS_JIT_SYNC=1 QJS_JIT_TICK=50 "$b/alloc-fail" -j "$jobs" -s $n "$f"
            done
            run "a new runtime, every request for memory fails" env ASAN_OPTIONS=detect_leaks=0 "$b/alloc-fail" -j "$jobs" -
            # the requests of the compilers for machine code
            [ "$name" != alloc-fail ] || for m in sys sys-on; do
                for f in hot wasm regexp strings; do
                    run "$f.js, requests of the compilers fail ($m)" env QJS_JIT_SYNC=1 QJS_JIT_TICK=50 "$b/alloc-fail" -j "$jobs" -m $m -s 7 "tests/alloc-fail/scripts/$f.js"
                done
            done;;
        jit-asan)
            run "API" "$b/api-test$exe"
            run "JIT, in every mode" env ASAN_OPTIONS=detect_leaks=0 FEW=1 JOBS="$jobs" sh tests/jit/run.sh "$b/qjs" "$b/modes";;
        jit-checks)
            run "JIT, in every mode" env JOBS="$jobs" sh tests/jit/run.sh "$b/qjs" "$b/modes"
            run "saved code" saved
            run "WebAssembly" env JOBS="$jobs" TMPDIR="$b" sh tests/wasm/run.sh "$b/qjs"
            [ "$sys" != Linux ] || run "code linked into a program" linked;;
        collector*)
            run "collector" env JOBS="$jobs" bash tests/gc/run.sh "$b/gc-run$exe" "$b/qjs$exe"
            run "weak cells and hooks of hosts" "$b/embed-gc-test$exe"
            for gc in "QJS_GC_PIECES=1000" "QJS_GC_PIECES=20 QJS_GC_SMALL=1"; do
                run "engine tests, $gc" env $gc "$b/run-test262$exe" -c tests.conf -x tests/embed-excluded.txt
                run "API, $gc" env $gc "$b/api-test$exe"
                run "interface for hosts, $gc" env $gc "$b/embed-host-test$exe"
                run "memory, calls and WebAssembly of hosts, $gc" env $gc "$b/embed-mem-test$exe"
                run "JIT, in every mode, $gc" env $gc ASAN_OPTIONS=detect_leaks=0 FEW=1 JOBS="$jobs" sh tests/jit/run.sh "$b/qjs" "$b/modes"
            done;;
        jit-host)
            run "JIT, in every mode" env JOBS="$jobs" sh tests/jit/run.sh "$b/qjs" "$b/modes"
            run "WebAssembly" env JOBS="$jobs" TMPDIR="$b" sh tests/wasm/run.sh "$b/qjs";;
        embed*)
            basic -x tests/embed-excluded.txt
            run "interface for hosts" "$b/embed-host-test$exe"
            run "memory, calls and WebAssembly of hosts" "$b/embed-mem-test$exe"
            run "registers of suspended functions" "$b/qjs$exe" --std -m tests/suspended-registers.js host
            run "texts of errors" "$b/embed-texts-test$exe"
            run "weak cells and hooks of hosts" "$b/embed-gc-test$exe"
            [ "$name" != embed ] || run "JIT, in every mode" env FEW=1 JOBS="$jobs" sh tests/jit/run.sh "$b/qjs" "$b/modes";;
        wasm-only)
            basic
            run "WebAssembly" env JOBS="$jobs" TMPDIR="$b" sh tests/wasm/run.sh "$b/qjs";;
        *) basic;;
    esac
    if [ "$name-$sys" = jit-Linux ]; then run "code linked into a program" linked; fi
    if [ "$name" = jit ] && [ -d test262/test ]; then run "test262" "$b/run-test262" -m -c test262.conf -a -t "$jobs"; fi
done
[ $bad = 0 ] && echo "all passed in $SECONDS s"
exit $bad
