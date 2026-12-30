#!/bin/bash
# usage: tests/gc/run.sh path/to/gc-run path/to/qjs. The tests of the garbage collector, each with every way to collect. Needs a build with QJS_ENV_VARS=ON,
# and QJS_GC_TRACE=ON for the tests that ask what the collector is doing. JOBS: how many at a time; FEW=1: shorter, for a build with a sanitizer; ONLY: a pattern of the names.
cd "$(dirname "$0")" || exit 2
ulimit -c 0 2>/dev/null
case $1$2 in *asan*|*tsan*) FEW=${FEW:-1};; esac
export RUN=$1 QJS=$2 T="" OUT; OUT=$(mktemp -d) || exit 2
command -v timeout > /dev/null && T="timeout ${LIMIT:-300}"
trap 'rm -rf "$OUT"' EXIT
steps=${FEW:+1000}; steps=${steps:-3000}; seeds=${FEW:+1}; seeds=${seeds:-1 2 3}
# SMALL: a small heap is looked at at every occasion; PIECES_CHECK: a search of the whole heap is always under way; KEEP: what lives stays in the nursery for a second
# collection whenever that is possible; Y_CHECK: the collection looks whether it knows all of its roots
modes=("QJS_GC_PIECES=0" "QJS_GC_PIECES=1000" "QJS_GC_PIECES=300 QJS_GC_SMALL=1" "QJS_GC_PIECES=20 QJS_GC_PIECES_CHECK=1" "QJS_GC_PIECES=300 QJS_GC_PIECES_CHECK=1"
       "QJS_GC_PIECES=300 QJS_GC_SMALL=1 QJS_Y_KEEP=2")

jobs_of() { # MODE
    local m=$1 t s
    for t in drop-then-collect large-dead-array running-generator large-blocks big-map keys-of-garbage held-then-collect hand-over open-variable open-variable-of-dead; do echo "$m|$t|$QJS --std -m $t.js"; done
    echo "$m|names-again|$QJS --std -m names-again.js"
    case $m in *PIECES_CHECK=1*) echo "$m|last-holder|$QJS --std -m last-holder.js";; esac
    echo "$m|wasm-objects|$QJS --std -m wasm-objects.js"
    for s in $seeds; do echo "$m|pieces $s|$QJS --std -m pieces.js $s $steps"; echo "$m|holders $s|$QJS -C --std holders.js $s $steps"; echo "$m|host-nodes $s|$RUN host-nodes.js $s $((FEW ? 100 : 300))"; done
    for t in let-go looks; do echo "$m|$t|$RUN $t.js x 0"; done
    echo "$m|stays open|$QJS --std -m open-variable-in-call.js"
    for s in $seeds; do echo "$m|stays-young $s|$QJS --std -m stays-young.js $s $((FEW ? 40 : 200))"; done
    for t in ui list dom pages editor weak churn; do echo "$m|program $t|$RUN programs.js $t 5 ${FEW:+1}5 fast"; done
    # the collection in one stop does not promise these: with compiled code it needs more than 64 MB
    case $m in *PIECES=0*) ;; *) for t in memory-limit memory-limit-again; do [ -n "$FEW" ] || echo "$m|$t|$QJS --memory-limit 65536 $t.js"; done;; esac
    # not in pieces of 20 us with the check: the program has taken all of its objects before the first search is over
    case $m in *PIECES=0*|*PIECES=20*CHECK=1*) ;; *) [ -n "$FEW" ] || echo "$m|scan-ends|$QJS --std -m scan-ends.js";; esac
    # with the check a search is always under way
    case $m in *PIECES=0*|*CHECK=1*) ;; *) echo "$m|rests|$RUN rests.js x 0";; esac
    echo "$m|switch-modes|$RUN switch-modes.js x 0"
    # how much memory is used and how often the heap is searched, which says nothing about a slow build
    case $m in *CHECK=1*|*PIECES=0*|*KEEP=2*) ;; *) for t in cycles queue grows leaps loads typed arrays strings; do [ -n "$FEW" ] || echo "$m|keeps up $t|$RUN keeps-up.js $t 0"; done;; esac
}
# what has to happen at the right moment, which is chance: tried until it did
often() {
    local w a m
    # nothing is made in a nursery: what the program makes is noticed in another way then
    echo "QJS_NONURSERY=1 QJS_GC_PIECES=1000|rests|$RUN rests.js x 0"
    for w in maps regs; do echo "QJS_NONURSERY=1 QJS_GC_PIECES=100 QJS_GC_SMALL=1|+$w go at free|$RUN goes-while-garbage-waits.js $w free"; done
    for a in pieces busy; do for m in "" "QJS_NONURSERY=1"; do echo "$m|switched-off $a|$RUN switched-off.js $a 0"; done; done
    for m in "QJS_GC_PIECES=1000" "QJS_GC_PIECES=1000 QJS_GC_SMALL=1"; do echo "$m|dropped-trees|$RUN dropped-trees.js $((FEW ? 15000 : 60000)) $((FEW ? 4 : 1))"; done
    for m in "" "SAVED=1 "; do for a in "" " QJS_JIT_MODE=off" " QJS_GC_SMALL=1" " QJS_GC_SMALL=1 QJS_JIT_MODE=off"; do
        echo "${m}QJS_GC_PIECES=1000$a|never-called|$RUN never-called.js $((FEW ? 40000 : 300000)) $((FEW ? 4 : 1))"; done; done
    echo "QJS_GC_PIECES=300 QJS_GC_SMALL=1 QJS_Y_KEEP=2 QJS_Y_CHECK=1 QJS_JIT_MODE=off|never-called|$RUN never-called.js 40000 4"
    for m in "QJS_GC_PIECES=1000" "QJS_GC_PIECES=1000 QJS_JIT_MODE=off"; do echo "$m|holes|$RUN holes.js $((FEW ? 60 : 400)) $((FEW ? 4 : 1))"; done
    for m in "QJS_GC_PIECES=1000" "QJS_GC_PIECES=20 QJS_GC_SMALL=1" "QJS_GC_PIECES=300 QJS_GC_SMALL=1 QJS_Y_KEEP=2" "QJS_GC_PIECES=20 QJS_GC_SMALL=1 QJS_JIT_MODE=off"; do
        echo "$m|parts-of-dead|$RUN parts-of-dead.js $((FEW ? 30 : 200)) $((FEW ? 4 : 1))"; done
    for m in "QJS_GC_PIECES=1000" "QJS_GC_PIECES=1000 QJS_JIT_MODE=off" "QJS_GC_PIECES=1000 QJS_GC_SMALL=1"; do echo "$m|ticker|$RUN ticker.js $((FEW ? 20 : 8)) 1"; done
    echo "QJS_GC_PIECES=1000 QJS_GC_SMALL=1|open-cells|$QJS --std open-cells.js"
    for m in "" "QJS_GC_PIECES=1000" "QJS_GC_PIECES=20" "QJS_GC_PIECES=20 QJS_GC_SMALL=1"; do for a in 20000 100000 400000; do echo "$m|bound $a|$RUN bound.js $a $((FEW ? 8 : a > 100000 ? 2 : 1))"; done; done
    for a in ui list dom pages editor weak churn feed game domvals; do echo "QJS_GC_PIECES=300 QJS_GC_SMALL=1 QJS_Y_KEEP=2 QJS_Y_CHECK=1|program $a|$RUN programs.js $a 5 ${FEW:+1}5 fast"; done
    # with few processors
    ! command -v taskset > /dev/null || for a in 1 2; do echo "QJS_GC_PIECES=1000|big-map on two processors $a|taskset -c 0,1 $QJS --std -m big-map.js"; done
    for w in maps regs; do for a in restore free end; do echo "QJS_GC_PIECES=100 QJS_GC_SMALL=1|+$w go at $a|$RUN goes-while-garbage-waits.js $w $a"; done; done
}
# One at a time, with nothing beside them: how much is in use while garbage is found depends on how the time of the processors is shared
alone() {
    local a m
    for m in "QJS_GC_PIECES=1000" "QJS_GC_PIECES=1000 QJS_GC_SMALL=1"; do for a in free limit arrays; do
        echo "$m|replaced-all-the-time $a|$RUN replaced-all-the-time.js $a $((FEW ? 8 : 1))"; done; done
    echo "QJS_GC_PIECES=1000|large-replaced|$RUN large-replaced.js $((FEW ? 6 : 40)) $((FEW ? 4 : 1))"
    # nothing waits until it is dead there: only the search of the whole heap finds garbage, while the program makes 2 GB a second
    echo "QJS_GC_PIECES=1000 QJS_GC_SMALL=1|large-replaced|$RUN large-replaced.js $((FEW ? 6 : 40)) 4"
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
run() { grep -- "${ONLY:-.}" | tr '\n' '\0' | xargs -0 -r -n 1 -P "$1" bash -c 'one "$1"' x >> "$OUT/all"; }
{ for m in "${modes[@]}"; do jobs_of "$m"; done; often; } | run "${JOBS:-4}"
alone | run 1
grep -v "^good$" "$OUT/all"
good=$(grep -c "^good$" "$OUT/all"); bad=$(grep -c "^FAIL" "$OUT/all")
echo "$good good, $bad bad"
[ "$bad" = 0 ] && [ "$good" != 0 ]
