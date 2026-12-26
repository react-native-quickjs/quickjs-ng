#!/bin/sh
# env-vars.sh QJS: an engine built without QJS_ENV_VARS does not listen to the environment, above all not to the variable that names a file with machine
# code. That file is a pipe here, which nobody writes to: a program that opened it would wait.
qjs=$1; d=$(mktemp -d "${TMPDIR:-/tmp}/env-vars.XXXXXX") || exit 1; trap 'rm -r "$d"' EXIT
mkfifo "$d/pipe"
src='let s = 0; for (let i = 0; i < 300000; i++) s += [i, {}].length; console.log(s)'
bad=0
for v in QJS_JIT_KEPT="$d/pipe" QJS_JIT_PROFILE="$d/pipe" QJS_JIT_KEEP="$d/out" QJS_JIT_RECORD="$d/out" QJS_JIT_PERFMAP="$d" QJS_JIT_STATS=2 QJS_JIT_LOG="$d" \
    QJS_Y_STOPN=1 QJS_Y_STATS=1 QJS_NONURSERY=1 QJS_GC_STATS=1 QJS_AOT_STATS=1 QJS_DEBUG_LEAK=1 QJS_WASM_CACHE="$d" QJS_DUMP_FLAGS=1; do
    out=$(env "$v" timeout 20 "$qjs" -e "$src" 2>&1); rc=$?
    [ "$rc:$out" = "0:600000" ] || { echo "FAIL ${v%%=*}: exit code $rc, $(echo "$out" | head -3)"; bad=1; }
done
[ "$(ls "$d")" = pipe ] || { echo "FAIL: files were written:" $(ls "$d"); bad=1; }
[ $bad = 0 ] && echo "env-vars: ok"
exit $bad
