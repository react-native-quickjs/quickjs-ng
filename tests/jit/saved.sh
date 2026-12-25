#!/bin/bash
# saved.sh QJS [FILE...]: each test from its saved code alone. A run writes the code, a second tries it and notes what did not hold, a third writes it again
# with that, and the last one has only the file and no compiler. Its output is the interpreter's.
q=$1; shift; here=$(cd "$(dirname "$0")" && pwd); d=$(mktemp -d "${TMPDIR:-/tmp}/saved.XXXXXX"); trap 'rm -rf "$d"' EXIT; ulimit -c 0
[ $# = 0 ] && set -- "$here"/*.js
one() {
    f=$1; n=$d/$(basename "$f" .js); opt=; grep -q "^import \|^export \|std\.\|os\." "$f" && opt=--std
    QJS_JIT_MODE=off timeout 60 "$q" $opt "$f" > "$n.want" 2>&1; want=$?
    QJS_JIT_VERIFY=1 QJS_JIT_KEEP=$n.c timeout 60 "$q" $opt "$f" > "$n.o1" 2>&1; r1=$?
    [ -s "$n.c" ] || { echo "nothing saved: $(basename "$f")"; return; }
    QJS_JIT_KEPT=$n.c QJS_JIT_KEPT_ONLY=1 QJS_JIT_LESSONS=$n.les timeout 60 "$q" $opt "$f" > "$n.o2" 2>&1; r2=$?
    QJS_JIT_KEEP=$n.c QJS_JIT_LESSONS=$n.les timeout 60 "$q" $opt "$f" > "$n.o3" 2>&1; r3=$?
    QJS_JIT_KEPT=$n.c QJS_JIT_KEPT_ONLY=1 timeout 60 "$q" $opt "$f" > "$n.o4" 2>&1; r4=$?
    [ "$want $want $want $want" = "$r1 $r2 $r3 $r4" ] && cmp -s "$n.want" "$n.o2" && cmp -s "$n.want" "$n.o4" ||
        echo "FAIL $(basename "$f"): exit codes $want, then $r1 $r2 $r3 $r4"
    if [ "$(basename "$f")" = script-loops.js ]; then
        QJS_JIT_KEPT=$n.c QJS_JIT_KEPT_ONLY=1 QJS_JIT_STATS=2 "$q" "$f" 2>&1 | grep -q "<eval>@[1-9]" || echo "FAIL script-loops.js: its loops are not entered"
    fi
    if [ "$(basename "$f")" = shared-routines.js ]; then
        QJS_JIT_KEEP=$n.c QJS_JIT_FEW=1 "$q" "$f" > "$n.o3" 2>&1; QJS_JIT_KEPT=$n.c QJS_JIT_KEPT_ONLY=1 "$q" "$f" > "$n.o2" 2>&1
        QJS_JIT_KEPT=$n.c QJS_JIT_KEPT_ONLY=1 QJS_JIT_KEPT_COPY=1 "$q" "$f" > "$n.o4" 2>&1
        cmp -s "$n.want" "$n.o2" && cmp -s "$n.want" "$n.o4" || echo "FAIL shared-routines.js: with all of them shared, or from a copy"
    fi
    rm -f "$n".*
}
export -f one; export q d
printf '%s\0' "$@" | xargs -0 -P "${JOBS:-4}" -I{} bash -c 'one "$1"' - {}
echo "saved code: $# tests"
