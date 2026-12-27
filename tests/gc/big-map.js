// A Map of many entries that lives, beside garbage in cycles, and one that is garbage itself: what is read back is right, and with a reader thread no stop has
// to go through all of a Map that lives.
const N = 300000, live = new Map(), set = new Set();
for (let i = 0; i < N; i++) { live.set(i, { i }); if (i % 3 === 0) set.add(live.get(i)); }
function ring(n) { let a = { n }; a.b = { a, m: new Map([[a, a]]) }; a.m = new Set([a.b]); return n; }
let s = 0;
for (let r = 0; r < 40; r++) {
    for (let i = 0; i < 5000; i++) s += ring(i);
    for (let i = r; i < N; i += 1009) { live.delete(i); live.set(i, { i }); }
}
(function () { const dead = new Map(); for (let i = 0; i < 20000; i++) dead.set({ dead }, dead); })();
let t = 0, u = 0;
for (const [k, v] of live) { if (k !== v.i) throw Error("entry " + k); t += v.i; }
for (const v of set) u += v.i;
if (s !== 40 * 5000 * 4999 / 2 || t !== N * (N - 1) / 2 || live.size !== N || u !== 3 * (N / 3) * (N / 3 - 1) / 2) throw Error("wrong " + [s, t, u, live.size]);
