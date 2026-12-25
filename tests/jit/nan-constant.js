// NaN as a constant in compiled code, after objects of all sizes have been made: what it is doesn't depend on what the allocator has done.
const log = typeof print === "function" ? print : console.log;
let keep = [];
const groups = []; for (let g = 0; g < 10; g++) groups.push(new RegExp("(a)".repeat(g) + "b"));
function make(n) {
    for (let i = 0; i < n; i++) {
        const o = { a: i }, l = [i], m = [i, i, i, i, i, i, i], f = () => i, r = /(a)(b)?/.exec("xab" + i), e = { a: i, b: i, c: i, d: i, e: i, f: i, g: i, h: i };
        keep[i & 63] = [o, l, m, f, r, e, { ...e, i, j: i, k: i, l: i }, new Date(i), new Map([[i, i]]), groups[i % 10].exec("aaaaaaaaaab"), [..."abc"].map(c => c + i)];
    }
}
function sum(n, x) { let s = NaN; for (let i = 0; i < n; i++) if (x) s = i; return s; }
function known() { const z = 0; return z / z; }
function pick(b) { return b ? NaN : 1; }
function arr() { return [NaN, 1.5, -NaN]; }
function folded() { const inf = 1e999, x = inf - inf, y = inf * 0.0 + 2.5; return [x, y, x === x, x < 1, String(x), 2.5 + x]; }
function test() {
    const s = sum(3, false), k = known(), p = pick(true), a = arr();
    return [s, k, p, a, s === s, k !== k, p < 1, isNaN(p), Object.is(k, NaN), a.includes(NaN), a.indexOf(NaN), 1 / p, Math.max(p, 1), new Float64Array([p])[0], typeof p, folded()].join();
}
log(test());
make(3000);
let r; for (let i = 0; i < 6000; i++) { const t = test(); if (t !== r) log(i === 0 ? "first" : "later", r = t); }
function late(n) { let c = 0; for (let i = 0; i < n; i++) { const q = i > 5 ? NaN : i; if (q !== q) c++; } return c; }
log(late(20000));
