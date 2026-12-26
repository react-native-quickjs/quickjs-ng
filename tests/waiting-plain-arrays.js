import { assert, assertThrows } from "./assert.js";

// arrays of plain values in functions that wait for their first call: the values, what comes after them, and the positions of errors behind them
function numbers() {
    const a = [1, -2, 3.5, .25, 4., 0, 0.5,
        1e3, 0x10, 1_000, 7n, null, true, false, !0, !1, "a,]", '"', "\n", "é", 9 /* c */, 10 // d
        , 11, , 12, ...[13, 14], [15, [16, ]], ];
    return a;
}
const n = numbers();
assert(n.length, 28);
assert(n.slice(0, 7).join(), "1,-2,3.5,0.25,4,0,0.5");
assert(n.slice(7, 16).map(String).join(), "1000,16,1000,7,null,true,false,true,false");
assert(n.slice(16, 24).join("|"), 'a,]|"|\n|é|9|10|11|');
assert(!(23 in n) && n[24] === 12 && n[26] === 14 && n[27][1].length === 1);

function around(nullish, trueish) {
    const f = () => [1, nullish, 2, trueish, 3], falsey = 5;
    return [0, falsey, 1].concat(f(), [1, 2].length, [4, 5][1], [6]);
}
assert(around(8, 9).join(), "0,5,1,1,8,2,9,3,2,5,6");

function pattern(v) { let a, b; [a, b] = v; [a = 1, b] = [undefined, b]; for ([a] of [[4], [5]]); return a + b; }
assert(pattern([1, 2]), 7);

function position() {
    const t = [1, 2,
        3,
        4]; throw new Error(t.length);
}
try {
    position();
} catch (e) {
    assert(e.message, "4");
    assert(/waiting-plain-arrays\.js:29:\d+/.test(e.stack));
}
function exponents() { return [1, 2e4, 3, 4E-1, 5e+1, 6, , [7, 8e0], 9, x => x, 10, 11, .5e1, 1.e1]; }
assert(exponents().filter((x) => typeof x != "function").join(), "1,20000,3,0.4,50,6,7,8,9,10,11,5,10");
assert(exponents().length, 14);

for (const bad of ["[1e]", "[1, 2e+]", "[1, 1e1e1]", "[1e1x]", "[3in []]x", "[1, 2 3]", "[010]", "[1 2]", "[1, 2", "[- ]", "[1n.]", "[1a]", '["a]', "[1, 2] = [1]", "[nullx y]", "[!2 3]"]) {
    assertThrows(SyntaxError, () => new Function("'use strict'; function f() { return " + bad + "; }"));
}
