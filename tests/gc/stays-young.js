// What lives through a collection of the nursery stays in it for one more: every kind of object that is made there keeps all it holds, whether that is in the
// nursery too or old, whether it is dropped, replaced or handed over to something old meanwhile, and what dies is freed.
// qjs --std -m tests/gc/stays-young.js SEED ROUNDS, also with QJS_Y_KEEP=2, where cells always stay
let seed = +scriptArgs[1] || 1;
const ROUNDS = +scriptArgs[2] || 200, rnd = n => { seed = (Math.imul(seed, 1103515245) + 12345) & 0x7fffffff; return (seed >>> 8) % n; };
const old = [];
for (let i = 0; i < 500; i++) old.push({ i, name: "old " + i, last: null });
class Box { #v; constructor(v) { this.#v = v; } get v() { return this.#v; } }
function plain() { return this === undefined ? 1 : this.k; }

// [make(i, other), check(value, i)]: `other` is an entry made before, young or old
const kinds = [
    [(i, other) => ({ i, s: "text " + i, other, in: { i } }), (v, i) => v.i === i && v.s === "text " + i && v.in.i === i],
    [(i, other) => [i, "text " + i, other, [i + 0.5]], (v, i) => v[0] === i && v[1] === "text " + i && v[3][0] === i + 0.5],
    [(i, other) => { let n = i; return { add: () => ++n, get: () => n, other }; }, (v, i) => { const a = v.get(); v.add(); return a >= i && v.get() === a + 1; }],
    [(i, other) => plain.bind({ k: i, other }), (v, i) => v() === i],
    [(i, other) => function () { return i; }, (v, i) => v() === i && v.prototype.constructor === v && new v() instanceof v],
    [(i, other) => ({ big: 10n ** 30n + BigInt(i), sym: Symbol("s" + i), other }), (v, i) => v.big === 10n ** 30n + BigInt(i) && v.sym.description === "s" + i],
    [(i, other) => { const o = { i, me: null, old: old[i % 500] }; o.me = o; return o; }, (v, i) => v.me === v && v.i === i && v.old.i === i % 500],
    [(i, other) => new Box({ i, other }), (v, i) => v.v.i === i],
    [(i, other) => new Map([[i, { i }], ["o", other]]), (v, i) => v.get(i).i === i],
    [(i, other) => { const g = (function* () { let k = i; for (;;) yield { k: k++, other }; })(); g.next(); return { g, at: 1 }; }, (v, i) => v.g.next().value.k === i + v.at++],
    [(i, other) => { const o = Object.create({ up: i }); for (let k = 0; k < 12; k++) o["p" + (i + k) % 40] = k; o.other = other; return o; },
        (v, i) => v.up === i && v["p" + (i + 11) % 40] === 11],
    [(i, other) => { const o = {}; o.ref = new WeakRef(o); o.rope = ("a" + i).repeat(20) + ("b" + i).repeat(20); return o; },
        (v, i) => v.ref.deref() === v && v.rope.length === 40 * (1 + String(i).length)],
    [(i, other) => { const a = []; a.length = 3; a[1] = { i, other }; return a; }, (v, i) => !(0 in v) && v[1].i === i && v.length === 3],
];
const N = 4000, ring = new Array(N).fill(null);        // what is in it lives for some rounds: first young, then handed over to old objects or dropped
let at = 0, made = 0;
function make() {
    const k = rnd(kinds.length), i = made++, e = { k, i, v: kinds[k][0](i, ring[rnd(N)]?.v ?? null) };
    ring[at] = e;
    at = (at + 1) % N;
    return e;
}
function check(e) { if (!kinds[e.k][1](e.v, e.i)) throw Error("kind " + e.k + " number " + e.i + " is not what it was"); }
for (let round = 0; round < ROUNDS; round++) {
    for (let n = 200 + rnd(1500); n > 0; n--) make();
    for (let n = 100; n > 0; n--) { const e = ring[rnd(N)]; if (e) check(e); }
    for (let n = 30; n > 0; n--) {
        const o = old[rnd(500)], e = ring[rnd(N)];
        if (o.last) check(o.last);
        o.last = rnd(3) ? e : null;                     // an old object gets hold of it, or lets go of one
        if (e && rnd(4) === 0) ring[rnd(N)] = null;
    }
    if (rnd(20) === 0) for (let k = 0; k < N; k++) if (ring[k]) ring[k] = { k: ring[k].k, i: ring[k].i, v: ring[k].v };
    if (rnd(40) === 0) std.gc();
    if (rnd(30) === 0) for (const e of ring) if (e) check(e);
    // chains through what others hold would keep everything
    for (const e of ring) if (e && e.v && typeof e.v === "object" && "other" in e.v && rnd(8) === 0) e.v.other = null;
}
for (const e of ring) if (e) check(e);
for (const o of old) if (o.last) check(o.last);
print("ok");
