#!/bin/sh
# Compare the JIT's modes: every program has to print the same in all of them.
#     tests/jit/run.sh <qjs of a build with QJS_JIT_DEBUG> [scratch directory]
# The first run, with the JIT off, is the reference. programs/ holds scripts, not modules. JOBS: so many programs at a time (4).
# FEW=1: only four of the modes, for a build that is slow. With QJS_JIT_SYNC=0 the compiler has a thread of its own, and what it takes from the program
# depends on the moment: that mode runs three times.
if [ "$1" = --one ]; then
    qjs=$2 dir=$3 js=$4
    case $js in */programs/*) as=--script;; *) as=;; esac
    name=$(basename "$js" .js)
    QJS_JIT_MODE=off "$qjs" $as "$js" > "$dir/$name.off" 2>&1 || { echo "FAIL $name: the interpreter itself"; exit 1; }
    bad=0
    rm -f "$dir/$name.code"           # what an earlier engine saved
    set -- "QJS_JIT_MODE=base" "QJS_JIT_SYNC=0" "QJS_JIT_SYNC=1 QJS_JIT_VERIFY=1" "QJS_JIT_SYNC=1 QJS_JIT_EXIT_EVERY=7"
    [ -n "$FEW" ] || set -- "QJS_JIT_MODE=base" "QJS_JIT_SYNC=1 QJS_JIT_VERIFY=1" "QJS_JIT_SYNC=0" "QJS_JIT_SYNC=0" "QJS_JIT_SYNC=0" "QJS_JIT_SYNC=1 QJS_JIT_EXIT_EVERY=7" "QJS_JIT_SYNC=1 QJS_JIT_EXIT_EVERY=101" "QJS_JIT_SYNC=1 QJS_JIT_EXIT_EVERY=6 QJS_JIT_TICK=1" \
        "QJS_JIT_SYNC=1 QJS_JIT_VERIFY=1 QJS_JIT_SHOWN=1" "QJS_JIT_SYNC=1 QJS_JIT_TICK=5" "QJS_JIT_SYNC=1 QJS_JIT_TICK=17" \
        "QJS_JIT_SYNC=1 QJS_JIT_KEEP=$dir/$name.code" "QJS_JIT_SYNC=1 QJS_JIT_KEPT=$dir/$name.code" \
        "QJS_JIT_SYNC=1 QJS_JIT_KEPT=$dir/$name.code QJS_JIT_KEPT_ONLY=1"
    for mode in "$@"; do
        env $mode "$qjs" $as "$js" > "$dir/$name.out" 2>&1
        rc=$?
        if [ $rc -ne 0 ] || ! cmp -s "$dir/$name.off" "$dir/$name.out"; then
            echo "FAIL $name ($mode), exit code $rc"
            diff "$dir/$name.off" "$dir/$name.out" | head -5
            bad=1
        fi
    done
    exit $bad
fi
qjs=${1:?usage: run.sh qjs [scratch directory]}
dir=${2:-$(dirname "$qjs")/jit-test}
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$dir" || exit 1
bad=0
# without QJS_JIT_DEBUG the variables below do nothing, and every program would be compared with itself
if QJS_JIT_MODE=off QJS_JIT_STATS=1 "$qjs" "$here/hot.js" 2>&1 >/dev/null | grep -q "jit: .* [1-9][0-9]* optimized"; then
    echo "FAIL: this build cannot switch the JIT off (QJS_JIT_DEBUG)"
    exit 1
fi
printf '%s\n' "$here"/*.js "$here"/programs/*.js | xargs -P "${JOBS:-4}" -I{} sh "$0" --one "$qjs" "$dir" {} || bad=1
# a run in which nothing was compiled proves nothing
QJS_JIT_SYNC=1 QJS_JIT_STATS=1 "$qjs" "$here/hot.js" 2>&1 >/dev/null | grep -q "jit: .* [1-9][0-9]* optimized" || { echo "FAIL: no optimized code was made"; bad=1; }
# without the engine's JS versions of array methods and of promise calls every result is still right, and many times slower
QJS_JIT_SYNC=1 QJS_JIT_STATS=1 "$qjs" "$here/this-arg.js" 2>&1 >/dev/null | grep -q "jit: 15 builtins in JavaScript" || { echo "FAIL: some builtins have no JS versions"; bad=1; }
[ $bad = 0 ] && echo "jit tests: ok"
exit $bad
