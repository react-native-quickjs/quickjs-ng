// Many small structures die at once, more than are freed in one go, while a part of each is still held in one of many ways, or was until a moment ago: the part stays
// as it is, and what nobody holds goes.
// gc-run tests/gc/parts-of-dead.js ROUNDS TIMES, with QJS_GC_PIECES=1000; TIMES: so much more may be in use with a sanitizer
const rounds = +scriptArgs[1], MB = 1048576, N = 20000, rows = new Array(N).fill(null);
let seed = 5, most = 0;
const rnd = n => { seed = (Math.imul(seed, 1103515245) + 12345) & 0x7fffffff; return (seed >>> 8) % n; };
const part = i => ({ i, text: "part " + i, list: [i, "x" + i, { i }] });
const row = i => ({ i, name: "row " + i, part: part(i), more: [part(i + 1), { deep: part(i + 2) }], twice: null });
function check(p, i) { if (p.i !== i || p.text !== "part " + i || p.list[0] !== i || p.list[1] !== "x" + i || p.list[2].i !== i) throw Error("part " + i + " is not what it was"); }
const old = [], weak = [];
// each takes a part of the row that dies, and looks at it when much else was made in between
const ways = [
    r => { const p = r.part, i = r.i; return () => check(p, i); },                          // a variable of a function
    r => { const o = { p: r.more[0], i: r.i + 1 }; return () => check(o.p, o.i); },         // a young object
    r => { old[r.i % 500] = r.more[1].deep; return null; },                                 // an old array, which drops it at some time
    r => { weak[r.i % 500] = new WeakRef(r.part); return null; },
    r => { r.twice = r.part; return null; },                                                // the row itself, twice
    r => { r.part.up = r; return null; },                                                   // a cycle
    r => { const l = r.more[1].deep.list; r.more.length = 0; return () => { if (l[1] !== "x" + l[0]) throw Error("list"); }; },
    r => { const s = r.part.text, o = {}; o[s] = r.i; return () => { if (o["part " + r.i] !== r.i) throw Error("name"); }; },     // a string that becomes a name
    r => null, r => null, r => null, r => null
];
// A part has a second owner while its row is found dead. That lets go of it while the row still waits to be freed: only something that counts nothing has the part then,
// a new array, while new strings and objects take the place of whatever is freed.
const M = 6000, owner = new Array(M).fill(null);
let group = new Array(M).fill(null);
function lastOwner(n) {
    const step = n % 6;
    if (step === 0) for (let i = 0; i < M; i++) { const r = group[i] = row(i); owner[i] = r.part; }
    if (step !== 5) return;
    for (let i = 0; i < M; i++) group[i] = null;
    for (let from = 0; from < M; from += 500) {
        const mine = [];
        for (let i = from; i < from + 500; i++) { mine.push(owner[i]); owner[i] = null; }
        let s = 0;
        for (let k = 0; k < 3000; k++) s += ("new " + k + from).length + [k, "y" + k].length;
        for (let i = 0; i < 500; i++) check(mine[i], from + i);
        if (s < 0) print(s);
    }
}
for (let i = 0; i < N; i++) rows[i] = row(i);
let made = N, looks = [];
for (let n = 0; n < rounds; n++) {
    const again = [];
    let here = null, hi = 0;                    // in a register only, over many polls
    for (let k = 0; k < 4000; k++) {
        const at = rnd(N), r = rows[at];
        rows[at] = row(made++);
        const f = ways[rnd(ways.length)](r);
        if (f) again.push(f);
        if (k % 97 === 0) { if (here) check(here, hi); here = r.more[0] || null; hi = r.i + 1; }
    }
    if (here) check(here, hi);
    for (const f of looks) f();
    lastOwner(n);
    looks = again;
    for (const w of weak) { const p = w && w.deref(); if (p) check(p, p.i); }
    for (const p of old) if (p) check(p, p.i);
    const h = dom.heap(); if (h > most) most = h;
}
for (let i = 0; i < N; i++) { const r = rows[i]; check(r.part, r.i); if (r.more.length) { check(r.more[0], r.i + 1); check(r.more[1].deep, r.i + 2); } }
const limit = 200 * MB * (+scriptArgs[2] || 1);
if (most > limit) throw Error("in use " + (most / MB).toFixed(1) + " MB");
print("ok, in use " + (most / MB).toFixed(1) + " MB at most");
