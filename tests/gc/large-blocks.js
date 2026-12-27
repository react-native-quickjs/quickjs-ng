// Small garbage in cycles, so that collections go on all the time, beside large blocks that live only for a moment: with a reader thread these may not pile up
// until its walk ends. The peak of memory tells.
const keep = [];
for (let i = 0; i < 400000; i++) keep.push({ a: i, b: { c: i } });
function rings(n) { for (let i = 0; i < n; i++) { const a = { i }; a.b = { a }; } }
let s = 0;
for (let r = 0; r < 1500; r++) {
    rings(300);
    const big = new Array(600000).fill(r);          // 4.8 MB of values, dead at once
    s += big[r];
}
if (s !== 1500 * 1499 / 2 || keep.length !== 400000 || keep[399999].b.c !== 399999) throw Error("wrong " + s);
