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
modes=("QJS_GC_PIECES=0" "QJS_GC_PIECES=1000" "QJS_GC_PIECES=20 QJS_GC_PIECES_CHECK=1" "QJS_GC_PIECES=300 QJS_GC_PIECES_CHECK=1")
# the thread that reads the heap
[ "$(uname -s)" != Linux ] || modes+=("QJS_GC_PIECES=300 QJS_GC_THREAD=1 QJS_GC_SMALL=1 QJS_GC_READ_ALL=1 QJS_GC_READ_CHECK=1" "QJS_GC_PIECES=1000 QJS_GC_THREAD=1")
# garbage is looked for among what became old together; the second looks at everything at every occasion
ages=("QJS_GC_PIECES=1000 QJS_GC_AGES=1" "QJS_GC_PIECES=300 QJS_GC_AGES=1 QJS_GC_SMALL=1")

jobs_of() { # MODE
    local m=$1 t s
    for t in drop-then-collect large-dead-array running-generator large-blocks big-map keys-of-garbage held-then-collect hand-over open-variable open-variable-of-dead; do echo "$m|$t|$QJS --std -m $t.js"; done
    echo "$m|names-again|$QJS --std -m names-again.js"
    case $m in *PIECES_CHECK=1*) echo "$m|last-holder|$QJS --std -m last-holder.js";; esac
    echo "$m|wasm-objects|$QJS --std -m wasm-objects.js"
    for s in $seeds; do echo "$m|pieces $s|$QJS --std -m pieces.js $s $steps"; echo "$m|holders $s|$QJS -C --std holders.js $s $steps"; echo "$m|host-nodes $s|$RUN host-nodes.js $s $((FEW ? 100 : 300))"; done
    for t in let-go looks; do echo "$m|$t|$RUN $t.js x 0"; done
    for t in ui list dom pages editor weak churn; do echo "$m|program $t|$RUN programs.js $t 5 ${FEW:+1}5 fast"; done
    # the collection in one stop does not promise these: with compiled code it needs more than 64 MB
    case $m in *PIECES=0*) ;; *) for t in memory-limit memory-limit-again; do [ -n "$FEW" ] || echo "$m|$t|$QJS --memory-limit 65536 $t.js"; done;; esac
    # not in pieces of 20 us with the check: the program has taken all of its objects before the first search is over
    case $m in *PIECES=0*|*PIECES=20*CHECK=1*) ;; *) [ -n "$FEW" ] || echo "$m|scan-ends|$QJS --std -m scan-ends.js";; esac
    # with the check a search is always under way
    case $m in *PIECES=0*|*CHECK=1*) ;; *) echo "$m|rests|$RUN rests.js x 0";; esac
    echo "$m|switch-modes|$RUN switch-modes.js x 0"
    # how much memory is used and how often the heap is searched, which says nothing about a slow build
    case $m in *CHECK=1*|*PIECES=0*) ;; *) for t in cycles queue grows leaps loads typed arrays strings; do [ -n "$FEW" ] || echo "$m|keeps up $t|$RUN keeps-up.js $t 0"; done;; esac
    # a runtime that goes takes its thread along; and what a full collection meets on its way, at whatever moment it comes
    case $m in *THREAD*) echo "$m|readers-end|$QJS --std -m readers-end.js"
        case $m in *READ_ALL*) for t in 1 2 3 4 5 6 7 8 9 10 11 12; do echo "$m|drop-then-collect $t|$QJS --std -m drop-then-collect.js"; done;; esac;; esac
}
# what has to happen at the right moment, which is chance: tried until it did
often() {
    local w a m
    # nothing is made in a nursery: what the program makes is noticed in another way then
    for m in "QJS_NONURSERY=1 QJS_GC_PIECES=1000" "${modes[4]:+QJS_NONURSERY=1 QJS_GC_PIECES=1000 QJS_GC_THREAD=1}"; do [ -z "$m" ] || echo "$m|rests|$RUN rests.js x 0"; done
    for m in "QJS_NONURSERY=1 QJS_GC_PIECES=100 QJS_GC_SMALL=1" "${modes[4]:+QJS_NONURSERY=1 QJS_GC_PIECES=20 QJS_GC_THREAD=1 QJS_GC_SMALL=1}"; do
        [ -z "$m" ] || for w in maps regs; do echo "$m|+$w go at free|$RUN goes-while-garbage-waits.js $w free"; done
    done
    for a in pieces ${modes[4]:+thread reader busy}; do for m in "" "QJS_NONURSERY=1"; do echo "$m|switched-off $a|$RUN switched-off.js $a 0"; done; done
    [ -z "${modes[4]}" ] || for a in arrays strings buffers; do echo "QJS_GC_PIECES=300 QJS_GC_THREAD=1 QJS_GC_SMALL=1 QJS_GC_READ_ALL=1|+kept-memory $a|$RUN kept-memory.js $a 0"; done
    [ -z "${modes[4]}" ] || echo "QJS_GC_PIECES=300 QJS_GC_THREAD=1 QJS_GC_SMALL=1 QJS_GC_READ_ALL=1|+resized-buffers|$RUN resized-buffers.js x 0"
    for m in "QJS_GC_PIECES=1000" ${modes[4]:+"QJS_GC_PIECES=1000 QJS_GC_THREAD=1" "QJS_GC_PIECES=1000 QJS_GC_THREAD=1 QJS_GC_SMALL=1" "QJS_GC_PIECES=1000 QJS_GC_THREAD=1 QJS_GC_SMALL=2"}; do for a in free limit; do [ "$m $a" = "QJS_GC_PIECES=1000 free" ] || echo "$m|replaced-all-the-time $a|$RUN replaced-all-the-time.js $a $(case "$FEW$m" in 1*|*SMALL=2*) echo 8;; *) echo 1;; esac)"; done; done
    for m in "QJS_GC_PIECES=1000 QJS_GC_SMALL=1" ${modes[4]:+"QJS_GC_PIECES=1000 QJS_GC_THREAD=1 QJS_GC_SMALL=1"}; do echo "$m|open-cells|$QJS --std open-cells.js"; done
    for m in "" "QJS_GC_PIECES=1000" "QJS_GC_PIECES=20" ${modes[4]:+"QJS_GC_PIECES=1000 QJS_GC_THREAD=1" "QJS_GC_PIECES=20 QJS_GC_THREAD=1 QJS_GC_SMALL=1"}; do for a in 20000 100000 400000; do echo "$m|bound $a|$RUN bound.js $a $((FEW ? 8 : a > 100000 ? 2 : 1))"; done; done
    for m in "QJS_GC_PIECES=1000" ${modes[4]:+"QJS_GC_PIECES=1000 QJS_GC_THREAD=1" "QJS_GC_PIECES=1000 QJS_GC_THREAD=1 QJS_GC_SMALL=2"}; do echo "$m|large-replaced|$RUN large-replaced.js $((FEW ? 6 : 40)) $((FEW ? 4 : 2))"; done
    # with few processors the program gets further between two reads of the thread
    if [ -n "${modes[4]}" ] && command -v taskset > /dev/null; then
        for a in 1 2 3 4 5 6 7 8; do echo "QJS_GC_PIECES=1000 QJS_GC_THREAD=1|big-map on two processors $a|taskset -c 0,1 $QJS --std -m big-map.js"; done
        for a in 1 2; do echo "${modes[4]}|readers-end on two processors $a|taskset -c 0,1 $QJS --std -m readers-end.js"; done
    fi
    for m in "QJS_GC_PIECES=100 QJS_GC_SMALL=1" "${modes[4]:+QJS_GC_PIECES=20 QJS_GC_THREAD=1 QJS_GC_SMALL=1}"; do
        [ -n "$m" ] || continue
        for w in maps regs; do for a in restore free end; do echo "$m|+$w go at $a|$RUN goes-while-garbage-waits.js $w $a"; done; done
        case $m in *THREAD*) echo "QJS_GC_PIECES=1 QJS_GC_THREAD=1 QJS_GC_SMALL=1|+weak map goes|$RUN weak-map-goes.js x 0"; echo "|hooks|sh hooks.sh $RUN"
            for a in 3 30 60; do [ -n "$FEW" ] || echo "QJS_GC_PIECES=1000 QJS_GC_THREAD=1 QJS_GC_READ_STALL=$a|keeps up loads|$RUN keeps-up.js loads 0"; done;; esac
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
{ for m in "${modes[@]}" "${ages[@]}"; do jobs_of "$m"; done; often; } | grep -- "${ONLY:-.}" | tr '\n' '\0' | xargs -0 -n 1 -P "${JOBS:-4}" bash -c 'one "$1"' x > "$OUT/all"
grep -v "^good$" "$OUT/all"
good=$(grep -c "^good$" "$OUT/all"); bad=$(grep -c "^FAIL" "$OUT/all")
echo "$good good, $bad bad"
[ "$bad" = 0 ] && [ "$good" != 0 ]
