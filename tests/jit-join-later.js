// Texts joined from elements whose checks come between the joins: when one of the checks fails, the interpreter joins again from the start.
import { assert } from "./assert.js";

const hex = Array.from({ length: 256 }, (_, i) => (i + 256).toString(16).slice(1));

function eight(h, u, o) { return h[u[o]] + h[u[o + 1]] + "-" + h[u[o + 2]] + h[u[o + 3]] + "-" + h[u[o + 4]] + h[u[o + 5]] + h[u[o + 6]]; }
function twenty(h, u, o) {
    return h[u[o]] + h[u[o + 1]] + h[u[o + 2]] + h[u[o + 3]] + "-" + h[u[o + 4]] + h[u[o + 5]] + "-" + h[u[o + 6]] + h[u[o + 7]] + "-" +
        h[u[o + 8]] + h[u[o + 9]] + "-" + h[u[o + 10]] + h[u[o + 11]] + h[u[o + 12]] + h[u[o + 13]] + h[u[o + 14]] + h[u[o + 15]];
}
const slow = (h, u, o, n, dash) => { let s = ""; for (let i = 0; i < n; i++) { if (dash.includes(i)) s += "-"; s += h[u[o + i]]; } return s; };

const u = new Uint8Array(4096).map((_, i) => i * 73);
function rounds(h, n) {
    for (let i = 0; i < n; i++) {
        const o = i & 1023;
        assert(eight(h, u, o), slow(h, u, o, 7, [2, 4]));
        assert(twenty(h, u, o), slow(h, u, o, 16, [4, 6, 8, 10]));
    }
}
rounds(hex, 3000);

// each kind of element that a check does not expect, at each place
const odd = [1, 1.5, undefined, null, true, "\u4e00", { toString() { return "obj"; } }, 10n, ""];
for (const v of odd) {
    for (let at = 0; at < 16; at++) {
        const h = hex.slice();
        h[u[at]] = v;
        assert(eight(h, u, 0), slow(h, u, 0, 7, [2, 4]));
        assert(twenty(h, u, 0), slow(h, u, 0, 16, [4, 6, 8, 10]));
        delete h[u[at]];
        assert(twenty(h, u, 0), slow(h, u, 0, 16, [4, 6, 8, 10]));
    }
    rounds(hex, 200);
}
// past the end of either array
assert(eight(hex, u, 4093), slow(hex, u, 4093, 7, [2, 4]));
assert(twenty(hex.slice(0, 100), u, 0), slow(hex.slice(0, 100), u, 0, 16, [4, 6, 8, 10]));

// what runs between two pieces runs once, whatever fails behind it
function counted(h, a, i, box) { return h[i] + (box.n++, h[i + 1]) + h[i + 2] + (a[box.n & 7] = i, h[i + 3]) + h[i + 4]; }
const box = { n: 0 }, a = [];
for (let i = 0; i < 4000; i++)
    assert(counted(hex, a, i & 127, box), [0, 1, 2, 3, 4].map((k) => hex[(i & 127) + k]).join(""));
assert(box.n, 4000);
for (const v of odd.slice(0, 5)) {
    for (let at = 0; at < 5; at++) {
        const h = hex.slice(), n = box.n;
        h[at] = v;
        assert(counted(h, a, 0, box), [0, 1, 2, 3, 4].map((k) => String(h[k])).reduce((x, y) => x + y));
        assert(box.n, n + 1);
    }
}

// the text so far is used twice
function twice(h, i) { const s = h[i] + h[i + 1], t = s + h[i + 2]; return s.length + t + h[i + 3]; }
for (let i = 0; i < 4000; i++)
    assert(twice(hex, i & 127), "4" + hex[i & 127] + hex[(i & 127) + 1] + hex[(i & 127) + 2] + hex[(i & 127) + 3]);
