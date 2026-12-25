var h = 0, kept = [];
function mix(h, v) { if (typeof v === "number") { if (v !== (v | 0)) v = v !== v ? 77 : Math.floor(v * 64) % 1000003 | 0; } else { const t = String(v); v = t.length * 31 + (t.charCodeAt(t.length >> 1) | 0); } return (h * 31 + v) | 0; }
function escape(o) { kept.push(o); if (kept.length > 9) kept.shift(); if (kept[0] && typeof kept[0] === "object" && kept[0].a !== undefined) kept[0].b = kept.length; }
class K0 { z = 0; #p = 1; 
constructor(u, v) { this.u = u; this.v = v; this.w0 = Math.clz32(v, -5); }
get(i) { return this.u; } sum(i) { this.u += i; return this.u + this.v; } twice(i) { return this.get(i) * 2; } get val() { return this.v; } }
class K1 { z = 2; 
constructor(u, v) { this.u = u; this.v = v; this.w1 = (v & 100); }
get(i) { return this.v; } sum(i) { this.u += i; return this.u + this.v; } twice(i) { return this.get(i) * 2; } get val() { return this.v; } }
function g2(p3) {
h = mix(h, +(4294967295 != 1.25));
if (4294967295 < 1e10) return ({ a: 1, b: 100, c: 0.5, d: 1.25 }).c;
return ~(p3.b);
}
function main4(c6, ar, ob) {
let m0 = -2147483648, m1 = c6; const t5 = new Float32Array(8);
if (c6 < m1) {
for (const p7 in ob) {
let n8 = (!(m1 === 3) ? 2147483647 : ((ar[(c6) & 15] << c6) | 0));
ar[c6] = ((c6 !== 2147483647 || m1 === c6) ? (3 * m1) : (c6 + 0));
}
for (const e9 of ar) {
if ((typeof e9 === 'undefined' || e9 == null)) {
if (!((e9 instanceof K0 || (-5 >>> 100) > ~(c6)))) {
let x10 = ar[c6 & 7];
ar[c6 & 7] = ar[(Math.sign(m1, m1)) & 15];
let x11 = ((100 + "") + 4294967295);
} else {
if (ar.length < 40) ar.push(g2({ d: ob.c, c: ob.a, b: ar.length, a: (-1 | 0) }));
for (let i12 = 12; i12 > 0; i12--) {
let { a: n13, zz: n14 = g2({ d: m0, c: -2147483648, b: c6, a: 65535 }) } = ob;
let x15 = (t5[6] % (1e10 >> -5));
}
}
}
}
}
if (t5[c6] > (-5 | 0)) {
t5[c6 & 7] = ar[c6 & 7];
const r16 = [];
} else {
let x17 = ob;
}
let { a: n18, b: n19 = g2(ob) } = ob;
n19--;
for (let i20 = 0; i20 < 60; i20 += 2) {
if (((!(i20 == c6) ? (i20 - c6) : ob.c) > i20 || g2(ob) < n19)) {
n19 >>= g2(ob);
h = mix(h, undefined);
} else {
let s21 = ((m0 + "") + (c6 !== 4294967295 ? n19 : n18));
}
m1 *= m1;
}
if ((g2(ob) * (m1 / 1e10)) != (ob.a | ob.a)) {
m0 *= (((ob.c | ar.length) * 65535) & ob.d);
}
ob.d += ob.d;
return m0 + m1;
}
{ const ar = [1, 2, 3, 4], ob = { a: 1, b: 2, c: 3, d: 4 };
for (let i = 0; i < 24; i++) { try { h = mix(h, main4(i, ar, ob)); } catch (e) { h = mix(h, e.name); } if (i % 4 === 3) { print(i, h); if (ar.length > 60) ar.length = 3; } } }
function main22(c24, ar, ob) {
let m0 = 1.25, m1 = c24; const t23 = new Uint8ClampedArray(8);
m0++;
for (let i25 = 0; i25 < 60; i25 += 2) {
ob.b = ~(c24);
for (const e26 of ar) {
if (ar.length < 40) ar.push((((m1 >> m1) + ob.d) | Math.max((c24 + i25), Math.imul(c24, 4294967295))));
}
let n27 = ar[c24];
if ((ar[(100) & 15] > Math.min(ar.length, g2({ a: m1, b: ("a" + i25), c: "", d: m1 })) || t23[c24 & 7] === ((m1 * i25) + ar.length))) {
for (let i28 = 12; i28 > 0; i28--) {
ar[2] = Math.fround((m1 | 0), (i28 - i28));
L30: for (let i29 = 0; i29 < 5; i29++) {
let n31 = ar[(g2(ob)) & 15];
switch ((ob.b >> i28) & 3) { case 0: n27 = ob.c; break; case 1: n27++; break; case 2: h = mix(h, n27); break; default: n27 = (m0 | i28); }
if ((c24 == i28 && (i29 !== m0 || (n27 != 1e-3 && i28 === c24)))) {
t23[i28] = n31;
m0 -= (ob && ob.c || (ob && ob.d || m0));
m0++;
} else {
const r32 = [g2(ob), ];
switch ((ar[8] + i28) & 3) { case 0: m1 = r32[8]; break; case 1: m1++;  case 2: h = mix(h, m1); break; default: m1 = ar[c24 & 7]; }
}
}
}
for (const e33 of ar) {
if (i25 === 12) { ar[2] = 1.5; }
}
} else {
for (const p34 in ob) {
const o35 = { a: +(n27 >= i25), b: p34, c: n27, d: 7 };
}
try {
if ((!(7 <= n27) || -2147483648 <= 1.25)) {
if (c24 === 2) {
h = mix(h, ar.pop());
for (let i36 = 0; i36 < 12; i36 += 2) {
for (let i37 = 0; i37 < 5; i37++) {
if (!(m0 < i36)) break;
h = mix(h, ((i25 - i36) + ar.length));
h = mix(h, ((ob && ob.a || -0) | 0));
h = mix(h, ar[(m1) & 15]);
}
h = mix(h, (ar[(n27) & 15] * ar[(i25) & 15]));
h = mix(h, ob.c);
}
h = mix(h, -0);
}
h = mix(h, ~(g2({ a: 1.25, b: m1, c: c24, d: c24 })));
}
} catch (e) { h = mix(h, e.name); }
}
h = mix(h, (t23[c24] - g2(ob)));
}
h = mix(h, t23[c24]);
h = mix(h, ((m0 - c24) * (c24 % 1e-3)));
h = mix(h, ({ d: c24, a: ob, b: m0, c: -0 }).d);
h = mix(h, (g2(ob) * (c24 - -2147483648)));
h = mix(h, Math.imul(1.25, ob.d));
h = mix(h, (g2(ob) >> Math.min(1, 1.25)));
return m0 + m1;
}
{ const ar = [1, 2, 3, 4], ob = { a: 1, b: 2, c: 3, d: 4 };
for (let i = 0; i < 24; i++) { try { h = mix(h, main22(i, [i, 2, 3], ob)); } catch (e) { h = mix(h, e.name); } if (i % 4 === 3) { print(i, h); if (ar.length > 60) ar.length = 3; } } }
function main38(c40, ar, ob) {
let m0 = 1e10, m1 = c40; const t39 = new Float64Array(8);
const r41 = [(ob && ob.c || (-1 << c40)), ob.b, +(-5 <= c40)];
for (const p42 in ob) {
for (const p43 in ob) {
let n44 = ob.a;
}
}
for (const e45 of r41) {
if ((g2({ a: 2, b: c40, c: "q", d: m0 }) < Math.abs(r41.length, (255 >> c40)) && (!((100 > c40 || c40 <= c40)) || (typeof e45 === 'string' && (1e10 < m1 || m1 === c40))))) {
const k46 = new K0(r41.length, -5);
}
}
for (const e47 of r41) {
h = mix(h, ar.join());
const r48 = [((c40 | 0) - ({ a: c40, b: c40 === -2147483648, c: 1, d: 1e-3 }).d), r41[(m1) & 15]];
for (let i49 = 0; i49 < 12; i49++) {
for (const p50 in ob) {
if (ob.c != ob.a) continue;
ob.c = -0;
}
ob.a = (g2(ob) + ob.d);
try {
let x51 = "ab";
r48[8] = (!(c40 <= c40) ? m1 : g2({ a: 1, b: i49, c: i49, d: i49 }));
ob.c = (ob && ob.d || c40);
} finally {
for (const e52 of r41) {
if (-(r41[c40 & 7]) <= (c40 | 0)) {
ob.b |= ob.a;
ob.a = ({ d: ({ a: i49, b: m0, c: c40, d: i49 }).a, c: (i49 >> -(-0)), b: (-(c40) | 0), a: -2147483648 }).a;
} else {
m0 &= (g2(ob) | 0);
const k53 = new K1(r48.length, g2({ a: ob.a, b: g2(ob), c: +(m0 == c40), d: (m1 >>> i49) }));
}
}
}
const r54 = [];
}
}
let n55 = 65535;
return m0 + m1;
}
{ const ar = [1, 2, 3, 4], ob = { a: 1, b: 2, c: 3, d: 4 };
for (let i = 0; i < 24; i++) { try { h = mix(h, main38(i, ar, { a: i, b: 1, c: 2, d: 3 })); } catch (e) { h = mix(h, e.name); } if (i % 4 === 3) { print(i, h); if (ar.length > 60) ar.length = 3; } } }
