#!/bin/sh
# memory-limit-catch.sh QJS: wherever the memory limit is met, the script does not catch it
q=$1; bad=0; t=$(mktemp) || exit 1
trap 'rm -f "$t"' EXIT
cat > "$t" <<'X'
var a = [], keep = null;
try { for (var i = 0; i < 64; i++) a.push(new Uint8Array(65536), { i, s: "x" + i }); for (;;) keep = { keep, s: [keep] }; } catch (e) { a = keep = null; print("caught " + e); }
X
n=0
while [ $n -lt 40 ]; do
    out=$("$q" --memory-limit $((9000 + n)) "$t" 2>&1)
    case $out in *"out of memory"*) case $out in *caught*) bad=1; echo "limit $((9000 + n)): $out";; esac;; *) bad=1; echo "limit $((9000 + n)): $out" | head -3;; esac
    n=$((n + 1))
done
exit $bad
