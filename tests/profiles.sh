#!/bin/sh
# profiles.sh QJS: the files of --cpu-prof, --heap-prof and --heap-snapshot say what the program did.
cd "$(dirname "$0")/profiles" || exit 2
q=$1; t=$(mktemp -d "${TMPDIR:-/tmp}/profiles.XXXXXX") || exit 2; bad=0
trap 'rm -f "$t/a.cpuprofile" "$t/a.heapprofile" "$t/a.heapsnapshot"; rmdir "$t"' EXIT
# it compares times: when the machine was busy and the program had to wait, it is tried again
for k in 1 2 3; do
    "$q" --cpu-prof "$t/a.cpuprofile" busy.js && "$q" check.js cpu "$t/a.cpuprofile" && break
    [ $k = 3 ] && { echo "FAIL cpu profile"; bad=1; }
done
"$q" --heap-prof "$t/a.heapprofile" busy.js && "$q" check.js alloc "$t/a.heapprofile" || { echo "FAIL allocation profile"; bad=1; }
"$q" --heap-snapshot "$t/a.heapsnapshot" heap.js && "$q" check.js heap "$t/a.heapsnapshot" || { echo "FAIL heap snapshot"; bad=1; }
exit $bad
