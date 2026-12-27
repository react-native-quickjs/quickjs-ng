#!/bin/bash
# [EMBED=1] build.sh DIR: DIR/reprl, the engine with its checks and with counted edges, for Fuzzilli; with EMBED=1 the one with the interface for hosts.
# Needs clang 19, cmake and ninja.
# Then: cp tests/fuzzilli/QjsProfile.swift FUZZILLI/Sources/Fuzzilli/Profiles/ and
#   FuzzilliCli --profile=qjs --jobs=2 --storagePath=CORPUS DIR/reprl
set -eE -o pipefail
src=$(cd "$(dirname "$0")/../.." && pwd); mkdir -p "$1"; dir=$(cd "$1" && pwd); cc=${CC:-clang-19}
cd "$src"
echo "engine: $(git describe --always --dirty 2>/dev/null || echo 'of no commit')"
rm -f "$dir/reprl"          # a build that fails leaves none, so nobody goes on with the one before
trap 'echo "FAILED: no $dir/reprl was made" >&2' ERR
if [ -z "$TPL" ]; then      # the directory with quickjs-jit-tpl.h
    cmake -S . -B "$dir/tpl" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER="$cc" -DQJS_JIT=ON -DQJS_JIT_DEBUG=ON \
        -DCMAKE_C_FLAGS=-DJS_ENABLE_DEBUGGER=0 > "$dir/cmake.log"
    ninja -C "$dir/tpl" -j"${JOBS:-3}" qjs_tpl_header > "$dir/tpl.log"
    TPL=$dir/tpl/jit-tpl
fi
flags='-std=gnu11 -D_GNU_SOURCE -DQUICKJS_NG_BUILD -DQJS_JIT=1 -DQJS_JIT_DEBUG=1 -DQJS_JIT_BASELINE=1 -DQJS_REGVM=1 -DQJS_AOT=1 -DQJS_NAN_BOXING64=1
    -DQJS_ENV_VARS=1 -DJS_ENABLE_DEBUGGER=0 -UNDEBUG -funsigned-char -w -g1 -O1'
[ -z "$EMBED" ] || flags="$flags -DQJS_EMBED=1"
export cc src dir TPL flags
one() { "$cc" -DQJS_JIT_BUILD_ID='"fuzzilli"' $flags -fsanitize-coverage=trace-pc-guard -I"$src" -I"$TPL" -c "$1" -o "$dir/$(basename "$1" .c).o"; }
export -f one
printf '%s\n' quickjs.c quickjs-jit-*.c libregexp.c libunicode.c dtoa.c | xargs -P"${JOBS:-3}" -n1 bash -c 'one "$1" || exit 255' _
"$cc" $flags -I. -c tests/fuzzilli/reprl.c -o "$dir/reprl.o"
objs=$(printf '%s\n' quickjs.c quickjs-jit-*.c libregexp.c libunicode.c dtoa.c | sed "s|\(.*\)\.c|$dir/\1.o|")
"$cc" -rdynamic $objs "$dir/reprl.o" -o "$dir/reprl" -lm -lpthread -ldl
echo "built $dir/reprl"
