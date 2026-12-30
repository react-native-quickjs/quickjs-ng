// Objects outlive the nursery and die one by one, so that a few of them are left in each of its blocks: new ones are made in the room between them, and the blocks
// do not get more and more.
// gc-run tests/gc/holes.js ROUNDS TIMES, with QJS_GC_PIECES=1000; TIMES: so much more may be in use with a sanitizer
const rounds = +scriptArgs[1], MB = 1048576, N = 40000, rows = new Array(N);
let seed = 3, most = 0;
const rnd = n => { seed = (Math.imul(seed, 1103515245) + 12345) & 0x7fffffff; return (seed >>> 8) % n; };
const row = i => ({ id: i, tags: [i, i + 1], pos: { x: i, y: i * 2 } });
for (let i = 0; i < N; i++) rows[i] = row(i);
for (let n = 0; n < rounds; n++) {
    for (let k = 0; k < 4000; k++) { const i = rnd(N); rows[i] = row(i); }
    if (n > rounds / 4) { const h = dom.heap(); if (h > most) most = h; }
}
for (let i = 0; i < N; i++) { const r = rows[i]; if (r.id !== i || r.tags[1] !== i + 1 || r.pos.y !== i * 2) throw Error("row " + i + " is not what it was"); }
const limit = 70 * MB * (+scriptArgs[2] || 1);
if (most > limit) throw Error("in use " + (most / MB).toFixed(1) + " MB");
print("ok, in use " + (most / MB).toFixed(1) + " MB at most");
