// the cells of captured variables are given up when an exit moves their values into a frame, and their memory is used again at once
var h = 0, kept = [];
function mix(h, v) { if (typeof v === "number") { if (v !== (v | 0)) v = v !== v ? 77 : Math.floor(v * 64) % 1000003 | 0; } else { const t = String(v); v = t.length * 31 + (t.charCodeAt(t.length >> 1) | 0); } return (h * 31 + v) | 0; }
function g0(p1, p2, p3) {
}
function g4(p5, p6) {
L8: for (let i7 = 0; i7 < 5; i7 += 2) {
p5[i7] = p5[i7];
}
}
function main33(c35, ar, ob) {
let m0 = -5, m1 = c35; const t34 = new Uint8ClampedArray(8);
let s36 = (c35 + "");
const f37 = (q) => { m0 = c35; return q + ob.d; }; h = mix(h, f37(ob.a));
for (let i38 = 0; i38 < 60; i38++) {
for (let i39 = 0; i39 < 12; i39++) {
for (const p40 in ob) {
}
try {
const o43 = { a: (m0 + ob.d), b: (g4([c35, i38], i39) + +(i39 > m0)), c: (ob && ob.c || (ob && ob.a || i39)), d: (({ a: 7, b: 1, c: i38, d: m0 }).d + ob.a) };
if ((((m1 + i39) !== s36.charCodeAt(m1) || -1 < 3) && (({ a: c35, b: i38, c: c35 != i38, d: -0 !== i39 }).c >= s36.length && (i38 + i38) === m0))) {
} else {
if (ar[c35] === t34[i38]) {
h = mix(h, ar.join());
}
}
} catch (e) {
for (const e46 of ar) {
if ((typeof e46 !== 'undefined' || !(!(e46 !== null)))) {
if ((s36.indexOf('a') < Math.abs(Math.sign(7, 65535), (m1 == m1 ? i39 : c35)) && ((m1 > 1e10 || c35 <= c35) || i38 == i39))) {
}
}
}
}
}
}
}
{ const ar = [1, 2, 3, 4], ob = { a: 1, b: 2, c: 3, d: 4 };
for (let i = 0; i < 24; i++) { try { h = mix(h, main33(i, ar, { a: i, b: 1, c: 2, d: 3 })); } catch (e) { h = mix(h, e.name); } if (i % 4 === 3) { print(i, h); if (ar.length > 60) ar.length = 3; } } }
