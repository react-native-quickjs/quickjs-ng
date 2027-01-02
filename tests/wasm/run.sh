#!/bin/sh
# Run the WebAssembly tests: tests/wasm/run.sh QJS [spec test directory]
#
# QJS is an engine built with -DQJS_WASM=ON. With QJS_JIT_DEBUG as well, the environment says how functions run: QJS_WASM_LAZY=1
# compiles each at its first call, =2 interprets all of them, =4 does that with the code for a debugger, =5 also
# collects garbage at each instruction, =6 has modules of all three kinds by turns; and QJS_WASM_CACHE names the folder for code that is kept. The directory has the
# official suite as wast2json converts it. JOBS: so many programs at a time (1).
qjs=${1:?usage: run.sh QJS [spec test directory]}
dir=$(dirname "$0")
work=$(mktemp -d "${TMPDIR:-.}/wasm-test.XXXXXX") || exit 2
bad=0 running=0
fail() { echo "FAILED: $*"; bad=1; : >"$work/bad"; }
# run a part beside others; `wait` before its output is compared. What fails in it is seen by the file
beside() { "$@" & running=$((running + 1)); [ "$running" -lt "${JOBS:-1}" ] || { wait; running=0; }; }

mode() {
    how=$1
    for t in int float convert control interp simd tail exceptions memory memories memory64 atomics threads bulk table globals calls refs frame stack places api invalid large typed; do
        QJS_WASM_LAZY=$how "$qjs" "$dir/$t.js" || fail "$t (QJS_WASM_LAZY=$how)"
    done
    QJS_WASM_LAZY=$how "$qjs" "$dir/fuzz.js" 1 500 >"$work/fuzz$how" || fail "fuzz (QJS_WASM_LAZY=$how)"
    # a loop whose last block is left out, with more than one way to it
    QJS_WASM_LAZY=$how "$qjs" "$dir/fuzz.js" 608 1 >>"$work/fuzz$how" || fail "fuzz, program 608 (QJS_WASM_LAZY=$how)"
    QJS_WASM_LAZY=$how "$qjs" "$dir/exn-fuzz.js" 1 300 >"$work/exn$how" || fail "exn-fuzz (QJS_WASM_LAZY=$how)"
    QJS_WASM_LAZY=$how "$qjs" "$dir/type-fuzz.js" 1 100 >"$work/type$how" || fail "type-fuzz (QJS_WASM_LAZY=$how)"
}
for how in 0 1 2; do beside mode $how; done
# the code for a debugger, which keeps every value in its slot, gives them too
debugger() {
    for t in int float convert control interp simd tail exceptions memory memories memory64 bulk table globals calls refs frame stack places api invalid typed; do
        QJS_WASM_LAZY=4 "$qjs" "$dir/$t.js" || fail "$t (QJS_WASM_LAZY=4)"
    done
}
debugged() { how=$1 as=$2 t=$3; shift 3; QJS_WASM_LAZY=$how "$qjs" "$dir/$t.js" "$@" >>"$work/$as" || fail "$t $* (QJS_WASM_LAZY=$how)"; }
both4() { debugged 4 fuzz4 fuzz 1 500; debugged 4 fuzz4 fuzz 608 1; }     # one file
beside debugger
beside debugged 4 exn4 exn-fuzz 1 300
beside debugged 4 type4 type-fuzz 1 100
beside both4
wait; running=0
# compiled and interpreted code give the same results and trap at the same places
cmp "$work/fuzz0" "$work/fuzz1" || fail "fuzz: compiled as a whole, and one by one"
cmp "$work/fuzz0" "$work/fuzz2" || fail "fuzz: compiled and interpreted"
cmp "$work/exn0" "$work/exn1" || fail "exn-fuzz: compiled as a whole, and one by one"
cmp "$work/exn0" "$work/exn2" || fail "exn-fuzz: compiled and interpreted"
cmp "$work/type0" "$work/type1" || fail "type-fuzz: compiled as a whole, and one by one"
cmp "$work/type0" "$work/type2" || fail "type-fuzz: compiled and interpreted"
for t in fuzz exn type; do cmp "$work/${t}0" "$work/${t}4" || fail "$t: compiled, and by the code for a debugger"; done
debugged 2 few2 exn-fuzz 1 20
debugged 5 few5 exn-fuzz 1 20
cmp "$work/few2" "$work/few5" || fail "exn-fuzz: a collection at each instruction"
# calls between modules; with 6 some have frames for a debugger and some have none
chain() { QJS_WASM_LAZY=$1 "$qjs" "$dir/chain-fuzz.js" 1 300 >"$work/chain$1" || fail "chain-fuzz (QJS_WASM_LAZY=$1)"; }
for how in 2 0 1 4 6; do beside chain $how; done
wait; running=0
for how in 0 1 4 6; do
    cmp "$work/chain2" "$work/chain$how" || fail "chain-fuzz: QJS_WASM_LAZY=2 and $how"
done
# structs and arrays, if the engine has them
if [ "$("$qjs" -e 'console.log(WebAssembly.validate(new Uint8Array([0, 97, 115, 109, 1, 0, 0, 0, 1, 3, 1, 0x5f, 0])))')" = true ]; then
    objects() {
        QJS_WASM_LAZY=$1 "$qjs" --std "$dir/gc.js" || fail "gc (QJS_WASM_LAZY=$1)"
        QJS_WASM_LAZY=$1 "$qjs" --std "$dir/gc-fuzz.js" 1 300 >"$work/gc$1" || fail "gc-fuzz (QJS_WASM_LAZY=$1)"
    }
    for how in 0 1 2 4; do beside objects $how; done
    wait; running=0
    for how in 0 1 2 4; do
        cmp "$work/gc0" "$work/gc$how" || fail "gc-fuzz: QJS_WASM_LAZY=0 and $how"
    done
    "$qjs" "$dir/gc-fuzz.js" 1 60 bytes || fail "gc-fuzz, damaged modules"
fi
# throwing through compiled and interpreted functions by turns
QJS_WASM_LAZY=3 "$qjs" "$dir/exceptions.js" || fail "exceptions (QJS_WASM_LAZY=3)"
QJS_WASM_LAZY=3 "$qjs" "$dir/exn-fuzz.js" 1 300 >"$work/exn3" || fail "exn-fuzz (QJS_WASM_LAZY=3)"
cmp "$work/exn0" "$work/exn3" || fail "exn-fuzz: compiled, and by turns"
"$qjs" "$dir/fuzz.js" 1 200 bytes >/dev/null || fail "fuzz, damaged modules"
QJS_WASM_LAZY=0 "$qjs" "$dir/exn-fuzz.js" 1 200 bytes || fail "exn-fuzz, damaged modules"

# kept code: made by the first run, used by the second, and not used when it is damaged, cut off or not ours alone
keep() { QJS_WASM_CACHE="$work/code" "$qjs" "$dir/large.js" >/dev/null || fail "kept code: $1"; }
keep "first run"
ls "$work"/code/*.jwc >/dev/null 2>&1 || echo "no code was kept: is this a build with QJS_JIT_DEBUG?"
keep "second run"
for f in "$work"/code/*.jwc; do
    [ -f "$f" ] || continue
    size=$(wc -c <"$f")
    printf 'x' | dd of="$f" bs=1 seek=$((size / 2)) conv=notrunc 2>/dev/null
done
keep "one byte changed"
for f in "$work"/code/*.jwc; do
    [ -f "$f" ] || continue
    dd if="$f" of="$f.cut" bs=100 count=1 2>/dev/null
    mv "$f.cut" "$f"
done
keep "cut off"
for n in 1 2; do
    QJS_WASM_CACHE="$work/code" "$qjs" "$dir/exn-fuzz.js" 1 300 >"$work/kept$n" || fail "kept code: exceptions, run $n"
    cmp "$work/exn0" "$work/kept$n" || fail "kept code: exceptions, run $n"
done
if [ -d "$work/code" ]; then
    chmod 0777 "$work/code"
    keep "a folder others may write to"
fi

if [ -n "$2" ]; then
    for how in 0 2 4; do
        QJS_WASM_LAZY=$how "$qjs" --std "$dir/spec.js" "$2"/*.json || fail "the official suite (QJS_WASM_LAZY=$how)"
    done
fi
[ ! -e "$work/bad" ] || bad=1
rm -r "$work"
exit $bad
