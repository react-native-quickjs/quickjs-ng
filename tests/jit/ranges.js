/* Indices that move along with a loop's counter, arrays made by Array, stores that call setters, ==, and lookups in maps. */
const P = (...a) => print(a.map(String).join(" "));
let h = 0; const mix = (v) => { h = (h * 31 + (v | 0)) | 0; };
/* three rows of a grid, by ++ */
function relax(x, x0, w, hgt) { const row = w + 2; for (let j = 1; j <= hgt; j++) { let last = (j - 1) * row, cur = j * row, next = (j + 1) * row, prev = x[cur]; ++last;
  for (let i = 1; i <= w; i++) prev = x[cur] = (x0[cur] + 0.25 * (prev + x[++cur] + x[++last] + x[++next])) * 0.5; } }
{ const w = 10, a = new Array(144), b = new Array(144); for (let i = 0; i < 144; i++) { a[i] = i % 7; b[i] = i % 5 + 0.5; } for (let k = 0; k < 300; k++) relax(a, b, w, 10); P(a.slice(12, 40).map(v => v.toFixed(5)).join()); }
/* counting down, two indices going up */
function am(a, i, x, w, j, c, n) { while (--n >= 0) { const v = x * a[i++] + w[j] + c; c = Math.floor(v / 1024); w[j++] = v & 1023; } return c; }
{ const a = [], w = []; for (let i = 0; i < 40; i++) { a.push(i * 7 & 1023); w.push(i); } for (let k = 0; k < 2000; k++) mix(am(a, k % 9, k & 1023, w, k % 7, 0, k % 30)); P(h, w.join()); }
/* past the end, before the start, zero turns, left early, from an unknown start */
function sum(a, from, k, n) { let s = 0, j = from; for (let i = k; i < n; i++, j++) { const v = a[j]; if (v === undefined) { s += 1000; continue; } s += v; } return s + j; }
function find(a, from, v, n) { let j = from; for (let i = 0; i < n; i++) if (a[j++] === v) return j; return -j; }
function back(a, from, n) { let s = 0, j = from; for (let i = 0; i < n; i++, j++) s = s * 3 + a[j - 1] | 0; return s; }
function dowhile(a, j, n) { let i = 0, s = 0; do { s += a[j++]; i++; } while (i < n); return s; }
const ten = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10];
for (let i = 0; i < 4000; i++) { mix(sum(ten, i & 3, 0, 6)); mix(find(ten, i & 1, 5, 8)); mix(back(ten, 1 + (i & 3), 6)); mix(dowhile(ten, i & 3, 5)); } P(h);
P(sum(ten, 6, 0, 6), sum(ten, -2, 0, 4), sum(ten, 20, 5, 5), sum(ten, 20, 7, 5), sum(ten, 0, -3, 7), sum(ten, 2147483646, 0, 3));
P(find(ten, 5, 10, 100), find(ten, 0, 77, 12), back(ten, 0, 3), back(ten, 9, 5), dowhile(ten, 9, 0), dowhile(ten, 9, 3), dowhile(ten, 10, 1), dowhile(ten, 0, 10));
for (let i = 0; i < 3000; i++) { mix(sum(ten, 6, 0, 6)); mix(find(ten, 5, 10, 100)); } P(h);
/* the array shrinks and the counter's end moves in the loop */
function shrink(a, n) { let s = 0, j = 0; for (let i = 0; i < n; i++, j++) { if (i === 5) a.length = 3; s = s * 5 + (a[j] === undefined ? 7 : a[j]) | 0; } return s; }
function moving(a, b) { let s = 0, j = 1; for (let i = 0; i < b.n; i++, j++) { s = s * 5 + (a[j] | 0) | 0; if (i === 3) b.n = 20; } return s; }
for (let i = 0; i < 3000; i++) { mix(shrink(ten.slice(), i % 97 ? 5 : 9)); mix(moving(ten, { n: i % 89 ? 3 : 6 })); } P(h);
/* a counter that goes round */
function round(a, i, n) { let c = 0, j = 0; for (; i <= n; i = (i + 1) | 0) { j++; if (++c > 40) break; mix(a[j] === undefined ? 1 : a[j]); } return c * 100 + j; }
for (let i = 0; i < 2000; i++) mix(round(ten, i & 3, 6)); P(h, round(ten, 2147483640, 2147483647), round(ten, 2147483640, 2147483646));
/* nested: the inner counter moves the outer's index */
function mat(a, b, c, n) { let p = 0; for (let i = 0; i < n; i++) { let q = 0; for (let j = 0; j < n; j++) { let s = 0, u = i * n, v = j; for (let k = 0; k < n; k++, v += n) s += a[u++] * b[v]; c[p++] = s; q++; } mix(q); } return c; }
{ const n = 9, a = [], b = [], c = new Array(81); for (let i = 0; i < 81; i++) { a[i] = i % 11; b[i] = i % 4 - 1.5; } for (let k = 0; k < 60; k++) mat(a, b, c, n); P(c.join()); }
/* Array */
function mk(k, n) { switch (k) { case 0: return new Array(); case 1: return new Array(n); case 2: return Array(n, 2); case 3: return new Array("x"); case 4: return Array(n); case 5: return new Array([n]); default: return new Array(1, n, "q"); } }
for (let i = 0; i < 6000; i++) { const a = mk(i % 7, i % 13); mix(a.length); a.push(i); mix(a.length); if (i % 7 === 1) { a[0] = 5; mix(a[0]); mix(0 in a ? 1 : 2); mix(1 in a ? 1 : 2); } } P(h);
for (const n of [-1, 1.5, 4294967296, NaN, 4294967295, 3.0, "3", null, undefined]) { let r; try { r = new Array(n).length; } catch (e) { r = e.name + ":" + e.message; } let q; try { q = one(n); } catch (e) { q = e.name; } P(r, q); }
function one(n) { return Array(n).length; } for (let i = 0; i < 3000; i++) mix(one(i & 15)); for (const n of [-1, 1.5, "a", 7.0]) { try { P(one(n)); } catch (e) { P(e.name, e.message); } }
class Sub extends Array { constructor(n) { super(n); this.k = 1; } } function sub(n) { return new Sub(n); } for (let i = 0; i < 3000; i++) { const s = sub(i & 7); mix(s.length + (s instanceof Sub) + s.k); } P(h);
/* filled in order while the length is there already */
function fill(n, m, f) { const a = new Array(n); for (let i = 0; i < m; i++) a[i] = f ? { i } : i * 0.5; return a; }
for (let i = 0; i < 3000; i++) { const n = i % 20, m = (i * 7) % 24, a = fill(n, m, i & 1); mix(a.length); let c = 0; for (const k in a) c++; mix(c); a.push(9); mix(a.length); mix(a.indexOf(9)); mix(a.pop()); } P(h);
{ const a = new Array(5); a[0] = 1; a[1] = 2; a.push(3); P(a.length, a.join(), Object.keys(a).join()); const b = fill(6, 3, 0); b[5] = 1; b[3] = 4; P(b.join(), b.length, 4 in b); }
/* setters */
class Box { constructor() { this._v = 0; this.n = 0; } set v(x) { if (x === 77) throw new RangeError("no " + x); this.n++; this._v = x; } get v() { return this._v; } }
class Box2 extends Box { set v(x) { super.v = x * 2; } get v() { return super.v + 1; } } class Box3 extends Box { } class Box4 extends Box { get v() { return 5; } } function store(o, x) { "use strict"; o.v = x; return o.v; } function tryStore(o, x) { try { return store(o, x); } catch (e) { return e.name.length; } }
const boxes = [new Box(), new Box2(), new Box3(), { v: 1 }, new Box4(), Object.freeze({ v: 3 }), new Proxy({ v: 1 }, {})];
for (let i = 0; i < 9000; i++) mix(tryStore(boxes[i % 7], i % 50)); P(h, boxes.slice(0, 5).map(b => b.n).join()); try { store(boxes[0], 77); } catch (e) { P(e.name, e.message); } P(store(boxes[2], 6));
{ let log = ""; const o = Object.create({ set z(v) { log += v; Object.defineProperty(this, "z", { value: v, writable: true, configurable: true, enumerable: true }); } }); function sz(o, v) { o.z = v; } for (let i = 0; i < 5; i++) sz(o, i); P(log, o.z); }
/* == */
const odd = { valueOf() { mix(3); return 5; } }, vals = [null, undefined, 0, 5, "5", "a", "a" + "", true, odd, ten, {}, NaN, 1.5, "", 5n, Symbol.iterator, "ab".slice(0, 1)];
function eq(a, b) { return a == b; } function ne(a, b) { if (a != b) return 1; return 0; }
for (let i = 0; i < 3000; i++) { mix(eq(ten, i & 1 ? ten : boxes) ? 1 : 2); mix(ne(i & 1 ? "x" + (i & 3) : null, "x1")); mix(ne(boxes[i % 4], null)); }
{ let s = ""; for (let r = 0; r < 3; r++) { s = ""; for (const a of vals) { for (const b of vals) s += (eq(a, b) ? 1 : 0) + (ne(a, b) ? "n" : "e"); } } P(s, h); }
/* maps, sets, code points */
class M extends Map { get(k) { return super.get(k) ?? "none"; } } const maps = [new Map([[1, 2], ["a", "b"], [NaN, 3], [-0, 4]]), new M([[1, 5]])], set = new Set([1, "a", odd]), wm = new WeakMap([[odd, 8]]);
function get(m, k) { return m.get(k); } function has(m, k) { return m.has(k); }
for (let i = 0; i < 4000; i++) { mix(get(maps[0], i & 3)); mix(has(maps[0], i & 3) ? 1 : 0); } P(h, get(maps[0], "a"), get(maps[0], NaN), get(maps[0], 0), get(maps[1], 7), get(maps[1], 1), get(wm, odd), get(wm, 1), has(set, "a"), has(set, odd), has(wm, odd), has(set, 9));
for (const m of [{}, null, 5, set, { get: Map.prototype.get }]) { try { P(get(m, 1)); } catch (e) { P(e.name); } } { const f = Map.prototype.get; function gc(m) { return f.call(m, 1); } for (let i = 0; i < 2000; i++) mix(gc(maps[0])); try { gc(set); } catch (e) { P(e.name); } }
function cps(s) { let r = 0; for (let i = 0; i < s.length; i++) r = (r * 31 + s.codePointAt(i)) | 0; return r; } for (let i = 0; i < 3000; i++) mix(cps(i & 1 ? "a\u{1F600}b\u{10ffff}" : "plain")); P(h, cps("\ud800"), cps("\ud800a"), cps("\udc00\ud800"), cps("\uffff"));
/* a method of a string that is read off an object */
class In { constructor(s) { this.input = s; this.pos = 0; } next() { return this.input.charCodeAt(this.pos++); } low() { return this.input.toLowerCase(); } }
{ const q = new In("Hello There"); for (let i = 0; i < 4000; i++) { q.pos = i % 11; mix(q.next()); mix(q.low().length); } P(h); q.input = { charCodeAt: () => 42, toLowerCase: () => "mine" }; P(q.next(), q.low()); q.input = "xyz"; q.pos = 9; P(q.next()); String.prototype.charCodeAt = function () { return 7; }; P(q.next()); q.input = 5; try { q.next(); } catch (e) { P(e.name); } }
/* a variable that is a double in the loop and something else in front of it */
function carry(a, n) { let t = a[0], u; for (let i = 1; i < n; i++) { u = a[i]; u = u * 0.5 + 0.25; t = u; u = "s"; u = i; } return t + u; }
for (let i = 0; i < 3000; i++) mix(carry(ten, i & 7) * 100); P(h, carry(["x"], 1), carry(ten, 5), carry([1n, 2], 2));
