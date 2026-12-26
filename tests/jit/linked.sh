#!/bin/bash
# linked.sh QJS "OBJECTS AND LIBRARIES" [FILE...]: saved code as a part of the program, the way an app has it. A run of QJS writes the code of a test,
# jit/unit.mjs makes an assembler file of it, and that is linked with the objects QJS is made of. The new program has the interpreter's output, and enters
# the code. CC: the compiler that links (clang). An app has data of its own, which moves the engine's variables apart: 64 KB of it is linked too, and none of it is zero.
q=$1; objs=$2; shift 2; here=$(cd "$(dirname "$0")" && pwd); d=$(mktemp -d "${TMPDIR:-/tmp}/linked.XXXXXX"); trap 'rm -rf "$d"' EXIT; ulimit -c 0
[ $# = 0 ] && set -- "$here"/shared-routines.js "$here"/many-shapes.js "$here"/script-loops.js "$here"/addshape.js
printf '\t.data\n\t.globl app_data\napp_data:\n\t.fill 65536, 1, 0x55\n' > "$d/data.S"; ${CC:-clang} -c "$d/data.S" -o "$d/data.o" || exit 1
bad=0
for f in "$@"; do
    n=$d/$(basename "$f" .js)
    QJS_JIT_MODE=off timeout 60 "$q" "$f" > "$n.want" 2>&1
    QJS_JIT_SYNC=1 QJS_JIT_UNIT=1 QJS_JIT_KEEP=$n.c timeout 60 "$q" "$f" > /dev/null 2>&1
    node "$here/../../jit/unit.mjs" "$n.c" --out "$d" --name "$(basename "$n")" > "$n.log" 2>&1 && ${CC:-clang} -c "$n.S" -o "$n.o" >> "$n.log" 2>&1 &&
        ${CC:-clang} -rdynamic $objs "$d/data.o" "$n.o" -o "$n.run" -lm -lpthread -ldl >> "$n.log" 2>&1 || { echo "FAIL $(basename "$f"): no program"; head -5 "$n.log"; bad=1; continue; }
    timeout 60 "$n.run" "$f" > "$n.got" 2>&1
    cmp -s "$n.want" "$n.got" || { echo "FAIL $(basename "$f"): other output"; diff "$n.want" "$n.got" | head -5; bad=1; }
    QJS_JIT_STATS=2 timeout 60 "$n.run" "$f" 2>&1 | grep -q "jit: .*@[0-9]" || { echo "FAIL $(basename "$f"): none of its code is entered"; bad=1; }
    # a unit that was made for another engine (a byte of the numbers in its head is changed): the compiler does the work
    if [ "$f" = "$1" ]; then
        node -e 'const fs = require("fs"), f = process.argv[1], b = fs.readFileSync(f); b[88] ^= 1; fs.writeFileSync(f, b)' "$n.c"
        node "$here/../../jit/unit.mjs" "$n.c" --out "$d" --name "$(basename "$n")" > "$n.log" 2>&1 && ${CC:-clang} -c "$n.S" -o "$n.o" >> "$n.log" 2>&1 &&
            ${CC:-clang} -rdynamic $objs "$d/data.o" "$n.o" -o "$n.run" -lm -lpthread -ldl >> "$n.log" 2>&1 || { echo "FAIL $(basename "$f"): no program with another head"; bad=1; }
        QJS_JIT_SYNC=1 QJS_JIT_STATS=1 timeout 60 "$n.run" "$f" > "$n.got" 2> "$n.err"
        cmp -s "$n.want" "$n.got" || { echo "FAIL $(basename "$f"): other output with a refused unit"; bad=1; }
        grep -q "jit: .* [1-9][0-9]* optimized" "$n.err" || { echo "FAIL $(basename "$f"): nothing is compiled when the unit is refused"; head -5 "$n.err"; bad=1; }
    fi
    rm -f "$n".*
done
echo "linked code: $# tests"
exit $bad
