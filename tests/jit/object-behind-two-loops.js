// A loop is made twice because of a test in it that never changes. Objects made in it that need not exist are still named by the records of what runs behind it.
const print = globalThis.print ?? console.log;
let h = 0;
function mix(h, v) { if (typeof v === "number") { if (v !== (v | 0)) v = 77; } else { const t = String(v); v = t.length * 31 + (t.charCodeAt(t.length >> 1) | 0); } return (h * 31 + v) | 0; }
class K { get(i) { return this.v; } sum(i) { this.u += i; return this.u + this.v; } twice(i) { return this.get(i) * 2; } }
function three(a, b) {
return 3;
}
function pass(a, b) {
return three(b, b.d);
}
function note(a, b) {
if ((1.25 * b) != 1e10) {
}
h = mix(h, 255);
}
function work(c, ar, ob) {
let m0 = 255, m1 = c; const bytes = new Uint8Array(8);
for (let i = 60; i > 0; i--) {
for (const key in ob) {
for (let j = 0; j < 5; j++) {
const obj = new K(ar.length, ar.length);
const rec = { a: c, b: ob.b, d: obj.twice(4) | 0 };
m1 >>= pass(ar, { a: j, b: obj.twice((i / j)), c: 0, d: 1 });
if ((c <= m1 || c === j)) break;
try {
h = mix(h, key);
bytes[i & 7] = obj.get(note(i, -m0));
} finally {
if ((rec.d / obj.sum(j)) == (j | 0)) {
}
}
}
}
}
}
{ const ar = [1, 2, 3, 4], ob = { a: 1, b: 2, c: 3, d: 4 };
for (let i = 0; i < 24; i++) { h = mix(h, work(i, [i, 2, 3], { a: i, b: 1, c: 2, d: 3 })); if (i % 4 === 3) { print(i, h); if (ar.length > 60) ar.length = 3; } } }
