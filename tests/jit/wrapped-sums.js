// Sums of which only the low 32 bits are wanted, rotations, and a loop that runs on two kinds of array. The values that a wrapping int
// cannot stand for come late, after the code was made for the others.
const out = [];
function sum4(a, b, c, d) { return (a + b + c + d) | 0; }
function diff(a, b, c) { return (a - b - c + 4294967295) | 0; }
function parts(a, i) { return (a[i] + a[i + 1] + (a[i + 2] >>> 0) + 0x9e3779b9) | 0; }
function kept(a, b, o) { const s = a + b; o.last = s; return (s + a) | 0; }
function toU(a, b) { return (a + b) >>> 0; }
function bits(a, b) { return (a ^ b) + (a & 255); }
function rot(x, y) {
    return [(x >>> 6 ^ x >>> 11 ^ x >>> 25 ^ x << 26 ^ x << 21 ^ x << 7) | 0, (x >>> 7 | x << 25) ^ y, (x << 5 | x >>> 27) + (y >>> 3 ^ y << 29),
            (x >>> 1 | y << 31), (x >>> 8 | x << 25), (x >>> 16 ^ x << 16)];
}
function mix(t, w) {
    let a = 0x6a09e667, b = 0xbb67ae85, i, x;
    for (i = 0; i < 64; i++) {
        if (i < 16) x = w[i];
        else {
            const p = w[(i + 1) & 15], q = w[(i + 14) & 15];
            x = w[i & 15] = ((p >>> 7 ^ p >>> 18 ^ p >>> 3 ^ p << 25 ^ p << 14) + (q >>> 17 ^ q >>> 19 ^ q >>> 10 ^ q << 15 ^ q << 13) + w[i & 15] + w[(i + 9) & 15]) | 0;
        }
        x = x + b + (a >>> 6 ^ a << 26) + t[i & 7];
        b = a;
        a = (x + (a & b)) | 0;
    }
    t[0] = a; t[1] = b;
}
const big = [1, -1, 2147483647, -2147483648, 4294967295, 4294967296, -4294967297];
for (let i = 0; i < 30000; i++) {
    const a = Math.imul(i, 0x9e3779b1), b = Math.imul(i + 7, 0x85ebca6b) >>> 0, c = big[i % 7], o = {};
    const r = sum4(a, b, c, i) + diff(a, b, i) * 3 + parts([a, b, a, c], i & 1) + kept(a, b, o) + o.last + toU(a, c) + bits(a, b);
    const q = rot(a, b | 0);
    if (i % 1501 === 0) out.push(r, q.join());
}
const odd = [0.5, -0.5, 1e10, 1e15, 2 ** 40, 2 ** 40 - 1, -(2 ** 40), 2 ** 53, 2 ** 53 + 2, 1e300, Infinity, -Infinity, NaN, -0, undefined, null, true, "7", "x",
             { valueOf() { out.push("asked"); return 2.75; } }];
for (const v of odd)
    for (const w of [1, 2 ** 53 - 1, v]) {
        const o = {};
        out.push([sum4(v, w, 1, 2), diff(w, v, 3), parts([v, w, 1, 5], 0), kept(v, w, o), o.last, toU(v, w), bits(v, w), rot(v, w)].join(" "));
    }
for (let n = 0; n < 400; n++) {
    const t1 = new Uint32Array(8), t2 = [1, 2, 3, 4, 5, 6, 7, 8], w1 = new Uint32Array(16), w2 = [];
    for (let i = 0; i < 16; i++) w1[i] = w2[i] = Math.imul(n + i, 0x01000193);
    if (n === 390) w2[3] = 0.5;
    if (n === 395) w2[5] = 1e200;
    if (n === 397) t2[2] = undefined;
    mix(t1, w1); mix(t2, w2); mix(t1, w2); mix(t2, w1);
    if (n % 100 === 0 || n > 388) out.push([t1[0], t1[1], t2[0], t2[1], w1[7], w2[7]].join());
}
let h = 0;
for (const s of out.map(String)) for (let i = 0; i < s.length; i++) h = (Math.imul(h, 31) + s.charCodeAt(i)) | 0;
console.log(out.slice(-14).join("\n"));
console.log(out.length, h);
