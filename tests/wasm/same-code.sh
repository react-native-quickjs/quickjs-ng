#!/bin/sh
# The interpreter's code for WebAssembly is the same in an engine with a debugger that is not used and in one without:
# tests/wasm/same-code.sh QJS QJS. Both are built with QJS_JIT_DEBUG, the second one with JS_ENABLE_DEBUGGER=0.
dir=$(dirname "$0")
work=$(mktemp -d "${TMPDIR:-.}/wasm-code.XXXXXX") || exit 2
bad=0
for t in "int.js" "control.js" "interp.js" "simd.js" "exceptions.js" "memory64.js" "tail.js" "fuzz.js 1 200" "exn-fuzz.js 1 100" "chain-fuzz.js 1 50"; do
    for n in 1 2; do
        [ $n = 1 ] && qjs=$1 || qjs=$2
        # shellcheck disable=SC2086
        QJS_WASM_LAZY=2 QJS_WASM_CODE=1 "$qjs" "$dir"/$t >/dev/null 2>"$work/$n" || { echo "FAILED: $t"; bad=1; }
    done
    [ -s "$work/1" ] || { echo "FAILED: $t has no code"; bad=1; }
    cmp "$work/1" "$work/2" || { echo "FAILED: $t has other code"; bad=1; }
done
rm -rf "$work"
[ $bad = 0 ] && echo "the same code"
exit $bad
