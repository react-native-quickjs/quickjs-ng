// The constant bound of a loop is loaded once also where the register is written by the moves of an edge; with moves into, out of and around the loop.
import { assert } from "./assert.js";

function def(a, b = 2) { let s = 0; for (let i = 0; i < 30; i++) s = (s + a * b) | 0; return s; }
function def2(a = 1, b = a ? 5 : 6, c = b || 7) { let s = 0; for (let i = 0; i < 9; i++) { for (let j = 0; j < 4; j++) s += a + b + c; } return s; }
function mixed(a, b = 3) {
    let s = 0, k = b > 2 ? a : b, z = 0;
    for (let i = 0; i < 12; i++) {
        const v = i & 1 ? k : z || 7, w = i > 5 && v;
        z = w ? (i & 2 ? 9 : i) : z;
        if (v === 100) continue;
        if (z === 11 && a === 77) break;
        s = s * 3 + (v ?? 1) + (w ? 2 : z) | 0;
    }
    return s + "," + k + "," + z;
}
function after(a, b = 1) { let s = 0; for (let i = 0; i < 10; i++) s += i; const t = a ? s : 30; for (let i = 0; i < 8; i++) s += a ? t : 10; return s + (b ? 1 : 30); }
function outer(n, b = 4) { let r = ""; for (let q = 0; q < n; q++) { const x = q & 1 ? b : 60; let s = 0; for (let i = 0; i < 60; i++) s += x; r += s + ";"; } return r; }
for (let k = 0; k < 400; k++) {
    assert(def(k), 60 * k);
    assert(def(k, 1), 30 * k);
    assert(def2(), 36 * 11);
    assert(def2(0), 36 * 12);
    assert(def2(0, 0), 36 * 7);
    assert(mixed(5), "1727968,5,9");
    assert(mixed(100), "2582,100,9");
    assert(mixed(77, 1), "1462248,1,9");
    assert(after(k & 1), k & 1 ? 406 : 126);
    assert(after(k & 1, 0), k & 1 ? 435 : 155);
    assert(outer(3), "3600;240;3600;");
    assert(outer(3, 1), "3600;60;3600;");
}
