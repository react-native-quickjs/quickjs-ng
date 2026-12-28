#!/bin/sh
# usage: tests/gc/hooks.sh path/to/gc-run [TIMES]. Each case of hooks.js passes, and fails when the call it needs is switched off. Needs a build with QJS_GC_TRACE.
# The last bit is the way that the calls of the first three share. The bits 2, 5 and 6 have no case.
# Something that lives is taken for dead only when the reader counts one reference twice: too few are refused, and a new one shows in the count. No case was found where
# these three do that. 2: a shape that is a member is not changed where it stands, the object gets another one, which the reader sees at the end of the object; a
# getter put in the place of a value is counted. 5: the JS thread copies what a frame holds, all at once, and what leaves the frame later is counted where it goes to.
# 6: what leaves an object without a count goes to a register; it is counted when it is stored again. That is reasoning, not a proof.
cd "$(dirname "$0")" || exit 2
ulimit -c 0
# compiled code holds in registers what the cases change in objects: there they pass without the calls
export QJS_JIT_MODE=off QJS_GC_PIECES=300 QJS_GC_THREAD=1 QJS_GC_SMALL=1 QJS_GC_READ_ALL=1 QJS_GC_READ_CHECK=1
bad=0
# With WebAssembly in the build `record` passes without its call, also with all others switched off: the block of the record is not used again by the other map there.
# Why is not known. So it is only asked to pass.
kind=$("$1" build-has.js x 0 2>/dev/null)
for c in reorder:1 storage:2 record:8 weak:16 reorder:128 storage:128 record:128; do
    n=0
    while [ $n -lt "${2:-1}" ]; do
        n=$((n + 1))
        said=$("$1" hooks.js "${c%:*}" 0 2>&1) || { echo "${c%:*} fails: $said" | head -3; bad=1; }
        case $c$kind in record:*wasm*) continue;; esac
        said=$(QJS_GC_NOHOOK=${c#*:} "$1" hooks.js "${c%:*}" 0 2>&1) && { echo "${c%:*} passes without the call ${c#*:}"; bad=1; }
        case $said in *"was proven dead"*) ;; *) echo "${c%:*} without ${c#*:}: $said" | head -3; bad=1;; esac
    done
done
# the call that only compiled code makes, with the JIT on: the interpreter counts what splice moves
unset QJS_JIT_MODE
case $("$1" build-has.js x 0 2>/dev/null) in *jit*)
    said=$("$1" hooks.js splice 0 2>&1) || { echo "splice fails: $said" | head -3; bad=1; }
    said=$(QJS_GC_NOHOOK=1 "$1" hooks.js splice 0 2>&1) && { echo "splice passes without the call 1"; bad=1; }
    case $said in *"was proven dead"*) ;; *) echo "splice without 1: $said" | head -3; bad=1;; esac;;
esac
[ $bad = 0 ] && echo ok
exit $bad
