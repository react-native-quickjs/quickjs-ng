#!/bin/sh
# linked.sh QJS WASMC "OBJECTS": modules compiled by WASMC (jit/wasmc.c, for this machine) as a part of the program, the way an app has them.
# OBJECTS are what QJS is linked from, with the libraries. CC: the compiler that links (clang). GUARD=--guard: for an engine with QJS_WASM_GUARD.
qjs=${1:?usage: linked.sh QJS WASMC OBJECTS}
wasmc=${2:?}
objs=${3:?}
here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d "${TMPDIR:-.}/wasm-linked.XXXXXX") || exit 2
trap 'rm -rf "$work"' EXIT
fail() { echo "FAILED: linked code: $*"; exit 1; }
hash() { sed -n '/_list:$/{n;p;}' "$1"; }
link() { ${CC:-clang} -c "$work/unit.S" -o "$work/unit.o" && ${CC:-clang} -rdynamic $objs "$work/unit.o" -o "$work/$1" -lm -lpthread -ldl; }

"$qjs" --std "$here/linked.js" write "$work" || fail "no modules"
"$qjs" --std "$here/linked.js" run "$work" >"$work/want" || fail "the engine itself"
grep -q '^answer 1$' "$work/want" || fail "the engine itself: $(tail -1 "$work/want")"
for m in one two; do "$wasmc" $GUARD -o "$work/$m.S" "$work/$m.wasm" 2>/dev/null || fail "$m.wasm is not compiled"; done
one=$(hash "$work/one.S") two=$(hash "$work/two.S")
[ -n "$one" ] && [ -n "$two" ] && [ "$one" != "$two" ] || fail "the assembler file has another form"

# the code of two.wasm says it is that of one.wasm, so the answer tells whether it is entered
# none.wasm has no functions: what is in front of large.wasm then takes no room
"$wasmc" $GUARD -o "$work/all.S" "$work/none.wasm" "$work/large.wasm" "$work/two.wasm" 2>/dev/null || fail "large.wasm is not compiled"
sed "s/$two/$one/" "$work/all.S" >"$work/unit.S"
link new || fail "no program"
"$work/new" --std "$here/linked.js" run "$work" >"$work/got" || fail "exit code"
grep -q '^answer 2$' "$work/got" || fail "it is not entered"
sed 's/^answer 2$/answer 1/' "$work/got" | cmp -s "$work/want" - || { diff "$work/want" "$work/got"; fail "other output"; }

# code made for another engine is left alone
sed 's/^\(\t\.long \)\([0-9]*\),\([0-9]*\)$/\19999,\3/' "$work/unit.S" >"$work/other.S"
cmp -s "$work/unit.S" "$work/other.S" && fail "the assembler file has no version"
mv "$work/other.S" "$work/unit.S"
link old || fail "no program"
"$work/old" --std "$here/linked.js" run "$work" >"$work/got" || fail "exit code with code for another engine"
cmp -s "$work/want" "$work/got" || { diff "$work/want" "$work/got"; fail "code for another engine is entered"; }
echo "linked code: ok"
