#!/bin/sh
# usage: tests/gc/hooks.sh path/to/gc-run [TIMES]. Each case of hooks.js passes, and fails when the call it needs is switched off. Needs a build with QJS_GC_TRACE.
# The last bit is the way that the calls of the first three share. The bits 2, 5 and 6 have no case.
cd "$(dirname "$0")" || exit 2
ulimit -c 0
export QJS_GC_PIECES=300 QJS_GC_THREAD=1 QJS_GC_READ_MB=0 QJS_GC_READ_ALL=1 QJS_GC_READ_CHECK=1 QJS_GC_LOCAL=0
bad=0
for c in reorder:1 storage:2 record:8 weak:16 reorder:128 storage:128 record:128; do
    n=0
    while [ $n -lt "${2:-1}" ]; do
        n=$((n + 1))
        said=$("$1" hooks.js "${c%:*}" 0 2>&1) || { echo "${c%:*} fails: $said" | head -3; bad=1; }
        said=$(QJS_GC_NOHOOK=${c#*:} "$1" hooks.js "${c%:*}" 0 2>&1) && { echo "${c%:*} passes without the call ${c#*:}"; bad=1; }
        case $said in *"was proven dead"*) ;; *) echo "${c%:*} without ${c#*:}: $said" | head -3; bad=1;; esac
    done
done
[ $bad = 0 ] && echo ok
exit $bad
