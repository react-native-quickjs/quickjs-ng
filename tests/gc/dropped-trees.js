// Trees without cycles are replaced all the time, so that all that dies does so by its count: what waits to be freed stays small next to what lives.
// gc-run tests/gc/dropped-trees.js ROUNDS TIMES, with QJS_GC_PIECES=1000; TIMES: so much more may be in use with a sanitizer
const rounds = +scriptArgs[1], slots = 8000, live = [], MB = 1048576;
const tree = (d, k) => d === 0 ? { array: [0, 1, 2, 3, 4, 5, 6, 7, 8, 9], string: "the string for key " + k + " in a leaf" } : { left: tree(d - 1, k), right: tree(d - 1, k) };
const sum = (t) => t.left ? sum(t.left) + sum(t.right) : t.array[9];
for (let i = 0; i < slots; i++) live.push({ k: i, t: tree(4, i) });
std.gc();
const base = dom.heap();
let most = 0, seed = 1;
for (let i = 0; i < rounds; i++) {
    seed = (seed * 16807) % 2147483647;
    live[seed % slots] = { k: i, t: tree(4, i) };
    if (i % 64 === 0) { const h = dom.heap(); if (h > most) most = h; }
}
let n = 0;
for (const x of live) n += sum(x.t);
if (n !== slots * 16 * 9) throw Error("wrong " + n);
if (most > (base * 1.5 + 28 * MB) * (+scriptArgs[2] || 1)) throw Error("in use " + (most / MB).toFixed(1) + " MB, at the begin " + (base / MB).toFixed(1));
print("ok, in use " + (most / MB).toFixed(1) + " MB at most, at the begin " + (base / MB).toFixed(1));
