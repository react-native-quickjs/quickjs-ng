class V { x = 0; y = 0; z = 0; constructor(x, y, z) { this.x = x; this.y = y; this.z = z; } }
function vsum(n) { var s = 0, i; for (i = 0; i < n; i++) { var v = new V(i, i + 1, i * 0.5); s = (s + v.x + v.y + v.z) | 0; } return s; }
// a field the constructor never stores keeps the initializer's value
class P { a = 0; b = 7; c = -3; constructor(a) { this.a = a; } }
function psum(n) { var s = 0, i; for (i = 0; i < n; i++) { var p = new P(i); s = (s + p.a + p.b + p.c) | 0; } return s; }
// null and false values on an object that escapes into an array
class R { pos = null; dir = null; hit = false; constructor(p) { this.pos = p; } }
function rkeep(n) { var a = [], i, t = 0; for (i = 0; i < n; i++) a.push(new R(i)); for (i = 0; i < a.length; i++) t = (t + a[i].pos + (a[i].dir === null ? 1 : 0) + (a[i].hit ? 100 : 0)) | 0; return t; }
// a double the constructor reads before it stores the field
class D { d = 1.5; s = 0; constructor(x) { this.s = this.d + x; this.d = x; } }
function dsum(n) { var t = 0, i; for (i = 0; i < n; i++) { var o = new D(i); t += o.s + o.d; } return t; }
// a prototype setter of a field's name: the definition makes an own field and does not call it
class S { x = 1; constructor(y) { this.y = y; } }
var calls = 0;
Object.defineProperty(S.prototype, 'x', { set(v) { calls++; }, get() { return -1000; }, configurable: true });
function ssum(n) { var t = 0, i; for (i = 0; i < n; i++) { var o = new S(i); t = (t + o.x + o.y) | 0; } return t; }
// a value that is not a constant
var base = { k: 5 };
class N { k = base.k; constructor(x) { this.x = x; } }
function nsum(n) { var t = 0, i; for (i = 0; i < n; i++) { var o = new N(i); t = (t + o.k + o.x) | 0; } return t; }
// private fields, with and without a value
class Q { #u; #w = 2; constructor(x) { this.x = x; } get u() { return this.#u === undefined ? 1 : 0; } get w() { return this.#w; } }
function qsum(n) { var t = 0, i; for (i = 0; i < n; i++) { var o = new Q(i); t = (t + o.x + o.u + o.w) | 0; } return t; }
// a static of the class itself (read through the class's own name), replaced while the program runs; a global's field
class I2 { static dc = { r: 1 }; hit = false; c = I2.dc; constructor(x) { this.x = x; } }
function isum(n) { var t = 0, i; for (i = 0; i < n; i++) { var o = new I2(i); t = (t + o.c.r + o.x + (o.hit ? 1 : 0)) | 0; } return t; }
var G = { d: { w: 3 } };
class J { g = G.d; constructor(x) { this.x = x; } }
function jsum(n) { var t = 0, i; for (i = 0; i < n; i++) { var o = new J(i); t = (t + o.g.w + o.x) | 0; } return t; }
var out = [], k, r;
for (k = 0; k < 30; k++) {
  if (k === 20) { I2.dc = { r: 5 }; G.d = { w: 7 }; }
  r = [vsum(3000), psum(3000), rkeep(500), dsum(3000), ssum(2000), nsum(2000), qsum(2000), isum(2000), jsum(2000)];
}
out.push(r.join(' '), 'calls ' + calls, 'own ' + Object.getOwnPropertyNames(new S(1)).join(','), JSON.stringify(new P(4)), JSON.stringify(new R(2)));
var text = out.join('\n'), hsh = 0;
for (k = 0; k < text.length; k++) hsh = (hsh * 31 + text.charCodeAt(k)) | 0;
globalThis.result = hsh;
