// Keys that somebody chose so that they would share a hash take about the time of random ones. With a shared hash 20,000 of them take a hundred
// times as long and more, so the limit leaves room for what memory and the collector do to a time in a build with sanitizers.
import { assert } from "./assert.js";

const N = 20000;
const now = () => performance.now();
const random = (n) => Math.floor(Math.random() * n);

function unique(make) {
    const s = new Set();
    while (s.size < N) s.add(make());
    return [...s];
}
function best(f, x) {
    let b = Infinity;
    for (let i = 0; i < 3; i++) { const t = now(); f(x); b = Math.min(b, now() - t); }
    return b;
}
function compare(name, f, chosen, others) {
    // a set that collides takes seconds: a sixteenth of it is tried first
    for (const some of [chosen.slice(0, chosen.length / 16), chosen]) {
        let t0, t1, tries = 0;
        // on a busy machine one of the two can be interrupted, but not each time
        do {
            t0 = best(f, others);
            t1 = best(f, some);
        } while (t1 > 6 * t0 + 20 && ++tries < 5);
        assert(tries < 5, true, `${name}: ${some.length} chosen keys took ${t1.toFixed(1)} ms, ${others.length} random ones ${t0.toFixed(1)} ms`);
    }
}
const fill = (keys) => { const o = {}; for (let i = 0; i < keys.length; i++) o[keys[i]] = i; return o; };
const set = (keys) => { const s = new Set(keys); for (const k of keys) if (!s.has(k)) throw new Error("lost"); };
const json = (keys) => "{" + keys.map((k) => JSON.stringify(String(k)) + ":1").join() + "}";
const parse = (text) => JSON.parse(text);

// text: every two characters of the first add up to the same sum with the multiplier 263, the second pair does so with every odd multiplier
const bits = (i, a, b, n) => Array.from({ length: n }, (_, k) => (i >> k & 1 ? b : a)).join("");
let thue = "ab", mirror = "ba";
while (thue.length < 128) [thue, mirror] = [thue + mirror, mirror + thue];
const texts = {
    pairs: Array.from({ length: N }, (_, i) => bits(i, "\u4e01\u4e00", "\u4e00\u4f07", 15)),

    thue: Array.from({ length: N }, (_, i) => bits(i, thue, mirror, 15)),
};
for (const [name, keys] of Object.entries(texts)) {
    const others = unique(() => Array.from(keys[0], (c) => String.fromCharCode(c.charCodeAt(0) & 0xff00 | 97 + random(26))).join("")), fresh = (a) => a.map((k) => (k + "!").slice(0, -1));
    compare(name + " as names", (a) => fill(fresh(a)), keys, others);
    compare(name + " in a Set", (a) => set(fresh(a)), keys, others);
}
compare("text in JSON", (a) => parse(json(a)), texts.pairs, unique(() => String.fromCharCode(...Array.from({ length: 30 }, () => 0x4e00 + random(256)))));

// numbers as names: all in one bucket of a table with up to 65,536
const names = [];
for (let v = 0n, step = 0x61c8864680b583ebn, x = (step << 31n) & 0xffffffffffffffffn, n = 0; n < 2 ** 31 && names.length < N; ) {
    // the numbers whose product has the upper bits 0: the next one is found by the three gaps such a sequence has
    if (x >> 48n === 0n) { names.push(n); }
    if (names.length < 200) { n++; x = x + step & 0xffffffffffffffffn; continue; }
    if (v === 0n) { v = 1n; const s = new Set(); for (let i = 1; i < names.length; i++) s.add(names[i] - names[i - 1]); compare.gaps = [...s].sort((a, b) => a - b).map((g) => [g, BigInt(g) * step & 0xffffffffffffffffn]); }
    let g = compare.gaps.find(([, d]) => (x + d & 0xffffffffffffffffn) >> 48n === 0n);
    g ??= [1, step];
    n += g[0]; x = x + g[1] & 0xffffffffffffffffn;
}
const numbers = unique(() => random(2 ** 31 - 1));
assert(names.length, N);
compare("numbers as names", fill, names, numbers);
compare("numbers in JSON", (a) => parse(json(a)), names, numbers);
const multiples = Array.from({ length: N }, (_, i) => i * 65536);
compare("numbers in JSON with a reviver", (a) => JSON.parse(json(a), (k, v) => v), multiples, numbers);

// numbers in a Set: the product h of each with the multiplier has h ^ h >>> 15 end in 16 zeros
const inverse32 = (m) => { let x = m; for (let i = 0; i < 5; i++) x = Math.imul(x, 2 - Math.imul(m, x)); return x; };
const back = inverse32(0x9e3779b1);
compare("numbers in a Set", set, Array.from({ length: N }, (_, i) => { const t = i * 3; return Math.imul(t << 16 | t << 1 & 0xfffe | t >> 14 & 1, back) | 0; }), numbers);
compare("multiples in a Set", set, Array.from({ length: N }, (_, i) => (i + 1) * 2 ** 40), numbers.map((x) => x + 0.5));
// doubles whose bits, mixed as splitmix64 does it, end in the same 32
const M = (1n << 64n) - 1n, unshift = (x, n) => { let y = x; for (let i = 0; i < 6; i++) y = x ^ y >> n; return y & M; };
const inverse64 = (m) => { let x = m; for (let i = 0; i < 6; i++) x = x * (2n - m * x) & M; return x; };
const i1 = inverse64(0x94d049bb133111ebn), i2 = inverse64(0xbf58476d1ce4e5b9n), dv = new DataView(new ArrayBuffer(8)), doubles = [];
for (let i = 1n; doubles.length < N; i++) {
    dv.setBigUint64(0, unshift(unshift(unshift(i << 32n, 31n) * i1 & M, 27n) * i2 & M, 30n));
    const d = dv.getFloat64(0);
    if (d === d) doubles.push(d);
}
compare("fractions in a Set", set, doubles, numbers.map((x) => x + 0.5));
const hex = (s) => s.replace(/a/g, "00").replace(/b/g, "01"), zero = hex(thue), one = hex(mirror);
const large = Array.from({ length: 4096 }, (_, i) => BigInt("0x01" + bits(i, zero, one, 12)));
compare("large BigInts in a Set", set, large, large.map((x) => x + (BigInt(random(2 ** 31)) << 90n)));

// shapes: two names each, with the same sum
const m = 0x61c88647, mm = Math.imul(m, m), pairs = [], any = [];
for (let i = 0; pairs.length < N; i++) {
    const a = (0x80000000 + i * 7) >>> 0, b = (0x9abcdef0 - Math.imul(a, mm)) >>> 0;
    if (b >>> 31) { pairs.push([a & 0x7fffffff, b & 0x7fffffff]); any.push([random(2 ** 31 - 1), random(2 ** 31 - 1)]); }
}
let keep;
compare("shapes", (a) => { keep = null; keep = a.map(([x, y]) => ({ [x]: 1, [y]: 2 })); }, pairs, any);

// the hash of a text depends neither on how its characters are kept nor on the pieces it is made of
for (const n of [0, 1, 2, 3, 4, 7, 8, 9, 15, 16, 17, 18, 30, 31, 32, 44, 45, 46, 47, 100, 1000, 5000]) {
    for (const last of ["", "\xe9", "\u4e00"]) {
        const text = Array.from({ length: n }, (_, i) => String.fromCharCode(97 + i * 7 % 26)).join("") + last;
        const wide = ("\u4e00" + text).slice(1), s = new Set([text]), o = { [text]: 1 };
        assert(s.has(wide), true);
        assert(o[wide], 1);
        assert(new Set([wide]).has(text), true);
        for (const at of [1, 2, 5, 13, 14, 15, 16, 17, n >> 1, n - 1].filter((x) => x > 0)) {
            let rope = text.slice(0, at);
            for (let i = at; i < text.length; i += at + 1) rope += text.slice(i, i + at + 1);
            assert(s.has(rope), true, "in pieces of " + at);
            let left = ""; for (let i = text.length; i > 0; i -= at + 2) left = wide.slice(Math.max(0, i - at - 2), i) + left;
            assert(s.has(left), true);
            assert(new Set([rope]).has(wide), true);
        }
    }
}
for (const v of [0, -0, 1, 2 ** 31, -(2 ** 31), 2 ** 53, 0.1, NaN, Infinity, 1e300, 5e-324]) assert(new Map([[v, 1]]).get(v), 1);
