/* Properties with every kind of value, written and read in new and old objects with one and more layouts. */
import { assert } from "./assert.js";
let seed = 7; const rnd = n => (seed = (seed * 1103515245 + 12345) & 0x7fffffff) % n;
const make = [() => rnd(100), () => -1 - rnd(1 << 30), () => 2 ** 30 + rnd(1000), () => rnd(100) / 8, () => true, () => false, () => null, () => undefined, () => "s" + rnd(50), () => "abcdefgh".repeat(40) + rnd(9), () => ({ q: rnd(9) }), () => [rnd(9)], () => Symbol.iterator, () => 12345678901234567890n + BigInt(rnd(9)), () => () => 1, () => -0, () => NaN];
const same = Object.is;
function K0(a, b) { this.a = a; this.b = b; this.c = a; }
function K1(a, b) { this.z = b; this.a = a; this.b = b; this.c = a; this.d = b; this.e = a; }
class K2 { x = null; a; b = undefined; c; constructor(a, b) { this.a = a; this.b = b; this.c = a; } set(a, b) { this.a = a; this.b = b; this.c = this.a; } }
const lits = [(a, b) => ({ a, b, c: a }), (a, b) => ({ b, a, c: a }), (a, b) => { const o = {}; o.a = a; o.b = b; o.c = a; return o; }, (a, b) => new K0(a, b), (a, b) => new K1(a, b), (a, b) => new K2(a, b), (a, b) => ({ ...{ a, b, c: a } }), (a, b) => ({ ...{ a: 1, b: 2 }, a, b, c: a }), (a, b) => { const { q, ...o } = { q: 1, a, b, c: a }; return o; }, (a, b) => Object.assign({}, { a, b, c: a }), (a, b) => JSON.parse('{"a":1,"b":2,"c":3}')];
function put(o, a, b) { o.a = a; o.b = b; o.c = a; }
function get(o) { return o.b; }
function swap(o, p) { const x = o.a; o.a = p.a; p.a = x; o.c = o.a; p.c = p.a; }
function over(o, v) { const old = o.b; o.b = v; return old; }
const kept = []; let bad = 0, n = 0;
function check(o, a, b, what) { n++; if (!same(o.a, a) || !same(o.b, b) || !same(o.c, a) || !same(get(o), b)) { bad++; assert(false, true, what + ": " + typeof a + " " + typeof b + " became " + typeof o.a + " " + typeof o.b); } }
for (const kinds of [[0], [0, 1], [0, 8], [4, 5, 6, 7], [10, 6], [10, 11, 7], [0, 3], [2, 0], make.map((_, i) => i)]) for (const shapes of [1, 2, 4, lits.length]) for (let i = 0; i < 400; i++) {
    const v = () => make[kinds[rnd(kinds.length)]](), a = v(), b = v(), s = i % shapes, o = lits[s](a, b);
    if (s !== 10) check(o, a, b, "made " + s);
    const a2 = v(), b2 = v(); put(o, a2, b2); check(o, a2, b2, "put " + s);
    const k = rnd(200), old = kept[k];
    if (old) { check(old.o, old.a, old.b, "kept"); const a3 = v(), b3 = v(); put(old.o, a3, b3); check(old.o, a3, b3, "old put"); old.a = a3; old.b = b3; swap(o, old.o); check(o, a3, b2, "swap 1"); check(old.o, a2, b3, "swap 2"); old.a = a2; const r = over(old.o, o), r2 = over(old.o, b3); if (!same(r, b3) || r2 !== o) bad++; put(o, a2, b2); }
    if (rnd(3) === 0) kept[k] = { o, a: a2, b: b2 };
    if (i % 50 === 0) { let s1 = ""; for (const key in o) s1 += same(o[key], key === "a" || key === "c" ? a2 : b2) ? "1" : key; if (/[abc]/.test(s1)) bad++; }
}
assert(bad, 0);
