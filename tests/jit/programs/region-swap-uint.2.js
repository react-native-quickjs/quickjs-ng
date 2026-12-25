var TRAIN = true; 
const out = [];
class Steps { constructor() { this.n = 0; } tick(k) { this.n = (this.n + k) & 0xffff; return this.n; } }   // a call in the loop makes it a region
const S = new Steps();
class Deck {
  constructor(n) { this.cards = []; for (let i = 0; i < n; i++) this.cards.push(n > 40 ? { id: i } : 'c' + i); this.g = 7; }
  // the elements change places through the field, read again for each access
  mix() { for (let i = this.cards.length; i !== 0;) { this.g = (this.g * 1103 + 12345) & 0xffff; const j = this.g % i; i--; const t = this.cards[i]; this.cards[i] = this.cards[j]; this.cards[j] = t; S.tick(j); } }
}
function flip(a, i, j, m) { for (let k = 0; k < m; k++) { S.tick(k); const t = a[i]; a[i] = a[j]; a[j] = t; } }
function half(a, i, j, v, m) { for (let k = 0; k < m; k++) { S.tick(k); const t = a[i]; a[i] = v; a[j] = t; } }   // not an exchange
function shr(x, m) { let r = 0; for (let k = 0; k < m; k++) { S.tick(k); r = (x >>> 0) / 4294967296 * (k + 5); } return r; }
function flr(x, y, m) { let r = 0; for (let k = 0; k < m; k++) { S.tick(k); r = Math.floor((x >>> 0) * y - 3.5); } return r + Math.floor(x * y); }
function bits(x, y, m) { let r = 0; for (let k = 0; k < m; k++) { S.tick(k); r = (x ^ 0x5bd1e995) + (~y) + (y >>> 15) + (x << 3); r = (r & 0xffffffff) >>> 0; } return r; }
let h = 0;
const mixin = (v) => { const s = String(v); for (let k = 0; k < s.length; k++) h = (h * 31 + s.charCodeAt(k)) | 0; };
const D = new Deck(52), E = new Deck(20), A = [{ a: 1 }, { a: 2 }, { a: 3 }], H = [{ b: 1 }, { b: 2 }, { b: 3 }];
const ids = (d) => d.cards.map((c) => typeof c === 'object' ? c.id : c).join();
for (let i = 0; i < 2000; i++) {
  if (i % 20 === 0) { D.mix(); E.mix(); mixin(ids(D)); mixin(ids(E)); }
  flip(A, i % 3, (i + 1) % 3, 3); half(H, i % 3, (i + 1) % 3, { b: i }, 2);
  mixin(shr(i * 7919 - 5000000, 3)); mixin(flr(i + 0.5, 0.75, 3)); mixin(bits(i * 7919, i - 1000, 3));
}
out.push(h, S.n, ids(D), ids(E), JSON.stringify([A, H]));
if (!TRAIN) {
const show = (f) => { let r; try { r = f(); r = Object.is(r, -0) ? '-0' : typeof r + ' ' + String(r); } catch (e) { r = e.name; } out.push(r); };
const dump = (a) => Array.from({ length: a.length }, (_, i) => i in a ? (typeof a[i] === 'object' ? JSON.stringify(a[i]) : typeof a[i] + String(a[i])) : 'hole').join();
const arrays = () => [[{ x: 1 }, { x: 2 }], ['a' + h, 'b' + h], [1, 2.5], [NaN, 'n'], [null, undefined], [{ x: 1 }, , { x: 3 }], new Float64Array([1, 2.5, 3]), new Uint8Array([1, 2, 3]), { 0: 'p', 1: 'q', length: 2 }, Object.freeze([{ f: 1 }, { f: 2 }])];
for (const [i, j] of [[0, 1], [1, 0], [0, 0], [0, 5], [5, 0], [0, 2], [-1, 0], [0, '1'], [0.5, 1]])
  for (const a of arrays()) { let e = ''; for (let k = 0; k < 2; k++) try { flip(a, i, j, 1); } catch (x) { e += x.name; } out.push(dump(a) + e); }
for (const a of arrays()) { let e = ''; for (let k = 0; k < 3; k++) try { half(a, 0, 1, { v: k }, 1); half(a, k & 1, 0, a[1], 2); } catch (x) { e += x.name; } out.push(dump(a) + e); }
{ const o = { same: 1 }, a = [o, o, o]; flip(a, 0, 1, 5); half(a, 0, 1, o, 3); a.length = 0; out.push(o.same); }   // one object in every place keeps its count
{ const a = []; for (let i = 0; i < 40; i++) a.push({ i }); for (let i = 0; i < 400; i++) flip(a, i % 40, (i * 7) % 40, 1 + (i & 1)); let s = 0; for (const x of a) s += x.i; out.push(s, dump(a)); }
{ const d = new Deck(5); let gets = 0; const c = d.cards; Object.defineProperty(d, 'cards', { get() { gets++; return c.slice(); } }); d.mix(); out.push(ids(d), gets); }
const vals = [0, -0, 1, -1, 2147483647, 2147483648, -2147483648, 4294967295, 4294967296, 1e10, -1e10, 1e300, 0.5, -0.5, NaN, Infinity, -Infinity, '12', 'x', null, undefined, true, 3n, { valueOf() { out.push('valueOf'); return -2; } }, Symbol()];
for (const v of vals) { show(() => shr(v, 1)); show(() => flr(v, 1, 1)); show(() => flr(v, 0.75, 1)); show(() => bits(v, 1, 1)); show(() => bits(1, v, 1)); }
}
globalThis.result = out.join('\n');
