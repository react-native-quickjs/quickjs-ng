#!/bin/bash
# usage: tests/gc/run.sh path/to/gc-run path/to/qjs. The tests of the garbage collector, each with every way to collect. Needs a build with QJS_ENV_VARS=ON,
# and QJS_GC_TRACE=ON for the reader's own tests. JOBS: how many at a time; FEW=1: shorter, for a build with a sanitizer; ONLY: a pattern of the names.
cd "$(dirname "$0")" || exit 2
ulimit -c 0 2>/dev/null
case $1$2 in *asan*|*tsan*) FEW=${FEW:-1};; esac
export RUN=$1 QJS=$2 T="" OUT; OUT=$(mktemp -d) || exit 2
command -v timeout > /dev/null && T="timeout ${LIMIT:-300}"
trap 'rm -rf "$OUT"' EXIT
steps=${FEW:+1000}; steps=${steps:-3000}; seeds=${FEW:+1}; seeds=${seeds:-1 2 3}
modes=("QJS_GC_PIECES=0" "QJS_GC_PIECES=1000 QJS_GC_LOCAL=1" "QJS_GC_PIECES=20 QJS_GC_LOCAL=1 QJS_GC_PIECES_CHECK=1" "QJS_GC_PIECES=300 QJS_GC_LOCAL=0 QJS_GC_PIECES_CHECK=1")
# the thread that reads the heap
[ "$(uname -s)" != Linux ] || modes+=("QJS_GC_PIECES=300 QJS_GC_THREAD=1 QJS_GC_READ_MB=0 QJS_GC_READ_ALL=1 QJS_GC_READ_CHECK=1" "QJS_GC_PIECES=1000 QJS_GC_LOCAL=1 QJS_GC_THREAD=25 QJS_GC_READ_MB=1")

jobs_of() { # MODE
    local m=$1 t s
    for t in drop-then-collect large-dead-array running-generator large-blocks big-map keys-of-garbage held-then-collect hand-over open-variable; do echo "$m|$t|$QJS --std -m $t.js"; done
    echo "$m|names-again|$QJS --std -m names-again.js"
    case $m in *LOCAL=1*) echo "$m QJS_GC_NOTES=1|last-holder|$QJS --std -m last-holder.js";; esac
    echo "$m|wasm-objects|$QJS --std -m wasm-objects.js"
    for s in $seeds; do echo "$m|pieces $s|$QJS --std -m pieces.js $s $steps"; echo "$m|holders $s|$QJS -C --std holders.js $s $steps"; done
    for t in let-go looks; do echo "$m|$t|$RUN $t.js x 0"; done
    for t in ui list dom pages editor weak churn; do echo "$m|program $t|$RUN programs.js $t 5 ${FEW:+1}5 fast"; done
    [ -n "$FEW" ] || echo "$m|memory-limit|$QJS --memory-limit 65536 memory-limit.js"
    case $m in *PIECES=0*) ;; *) [ -n "$FEW" ] || { echo "$m|memory-limit-again|$QJS --memory-limit 65536 memory-limit-again.js"; echo "$m|scan-ends|$QJS --std -m scan-ends.js"; };; esac
    # with the check a search is always under way
    case $m in *PIECES=0*|*CHECK=1*) ;; *) echo "$m|rests|$RUN rests.js x 0";; esac
    echo "$m|switch-modes|$RUN switch-modes.js x 0"
    # how much memory is used and how often the heap is searched, which says nothing about a slow build
    case $m in *CHECK=1*) ;; *LOCAL=1*) for t in cycles grows leaps loads typed arrays strings; do [ -n "$FEW" ] || echo "$m|keeps up $t|$RUN keeps-up.js $t 0"; done;; esac
    case $m in *THREAD*) echo "$m|readers-end|$QJS --std -m readers-end.js";; esac
}
# what has to happen at the right moment, which is chance: tried until it did
often() {
    local w a m
    for m in "QJS_GC_PIECES=100 QJS_GC_LOCAL=0 QJS_GC_FLOOR=1 QJS_GC_GROW=5" "${modes[4]:+QJS_GC_PIECES=20 QJS_GC_THREAD=1 QJS_GC_READ_MB=0}"; do
        [ -n "$m" ] || continue
        for w in maps regs; do for a in restore free end; do echo "$m|+$w go at $a|$RUN goes-while-garbage-waits.js $w $a"; done; done
        case $m in *THREAD*) echo "QJS_GC_PIECES=1 QJS_GC_THREAD=1 QJS_GC_READ_MB=0|+weak map goes|$RUN weak-map-goes.js x 0"; echo "|hooks|sh hooks.sh $RUN"
            for a in 3 30 60; do [ -n "$FEW" ] || echo "QJS_GC_PIECES=1000 QJS_GC_THREAD=25 QJS_GC_READ_MB=1 QJS_GC_READ_STALL=$a|keeps up loads|$RUN keeps-up.js loads 0"; done;; esac
    done
}
one() { # MODE|NAME|COMMAND: with a + before the name the test says ok when the moment was met
    local mode=${1%%|*} rest=${1#*|} f n=0 r
    local name=${rest%%|*} cmd=${rest#*|}
    f=$OUT/$(echo "$1" | cksum | tr ' ' .)
    while :; do
        env ASAN_OPTIONS=detect_leaks=0 $mode $T $cmd < /dev/null > "$f" 2>&1; r=$?; n=$((n + 1))
        case $name in +*) [ $r != 0 ] || grep -q "^ok" "$f" || { [ $n -lt 30 ] && continue; echo "the moment was never met" >> "$f"; r=1; };; esac
        break
    done
    if [ $r = 0 ] && ! grep -q "Sanitizer\|runtime error:" "$f"; then echo good; else echo "FAIL  $name [$mode], exit $r"; tail -n 12 "$f" | cut -c1-300 | sed 's/^/    /'; fi
}
export -f one
{ for m in "${modes[@]}"; do jobs_of "$m"; done; often; } | grep -- "${ONLY:-.}" | tr '\n' '\0' | xargs -0 -n 1 -P "${JOBS:-4}" bash -c 'one "$1"' x > "$OUT/all"
grep -v "^good$" "$OUT/all"
good=$(grep -c "^good$" "$OUT/all"); bad=$(grep -c "^FAIL" "$OUT/all")
echo "$good good, $bad bad"
[ "$bad" = 0 ] && [ "$good" != 0 ]
