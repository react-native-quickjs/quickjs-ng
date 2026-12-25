class V { x = 0; y = 0; z = 0; constructor(x, y, z) { this.x = x; this.y = y; this.z = z; } dot(o) { return this.x * o.x + this.y * o.y + this.z * o.z; }
  static sub(a, b) { return new V(a.x - b.x, a.y - b.y, a.z - b.z); } static scale(a, k) { return new V(a.x * k, a.y * k, a.z * k); } }
class Count { n = 1; step = 2; own = null; constructor(n, step) { this.n = n; this.step = step; } }   // integers until late, then fractions
class Slot { val = 0; next = null; constructor(val, next) { this.val = val; this.next = next; } }     // `next` is a Slot until late, then a number
class Nine { a = 0; b = 0; c = 0; d = 0; e = 0; f = 0; g = 0; h = 0; i = null; constructor(k, o) { this.a = k; this.b = k + 1; this.c = k * 0.5; this.h = k - 1; this.i = o; } }
function make(tag, base) {   // one class body, more than one class: each has its own initialiser and its own captured values
  return class Made { tag = tag; w = base; sum = 0; constructor(k) { this.w = base + k; this.sum = this.w * 2; } get() { return this.tag + this.sum; } };
}
const A = make('a', 1), B = make('b', 1000), C = make('c', 0.5);
class Run {
  constructor() { this.t = 0; }
  vec(p, q, k) { const d = V.sub(p, q), e = V.scale(d, k), f = new V(e.x, d.y, k); return d.dot(e) + f.dot(d); }
  count(i, late) { const c = new Count(i, late ? i + 0.25 : 3); return c; }
  slot(i, prev, late) { const s = new Slot(i, late ? i * 1.5 : prev); return s; }
  nine(i, o) { const n = new Nine(i, o); return n; }
  made(K, i) { const m = new K(i); return m; }
  pair(i) { const a = new A(i), b = new B(i), c = new C(i); return a.sum + b.sum - c.w; }
}
const r = new Run(), out = [], keep = [];
let h = 0, sum = 0, prev = null;
const add = (v) => { const s = String(v); for (let k = 0; k < s.length; k++) h = (h * 31 + s.charCodeAt(k)) | 0; };
const text = (o) => o === null || typeof o !== 'object' ? String(o) : o.constructor.name + '{' + Object.keys(o).map((k) => k + ':' + (o[k] !== null && typeof o[k] === 'object' ? '#' + Object.keys(o[k]).length : o[k])).join() + '}';
const N = 40000;
for (let i = 0; i < N; i++) {
  const late = i > N - 900 && i % 3 === 0;
  sum += r.vec(new V(i % 13, i / 7, 1), new V(0.5, i % 5, -i), (i % 9) / 4);
  const c = r.count(i, late), s = r.slot(i, prev, late), n = r.nine(i, s), m = r.made(i % 3 === 0 ? A : i % 3 === 1 ? B : C, i);
  sum += c.n + c.step + r.pair(i) + n.c + n.h + (typeof s.next === 'number' ? s.next : 0);
  prev = i % 40 === 0 ? null : s;
  if (i % 211 === 0 || (late && i % 30 === 0)) { add(text(c)); add(text(s)); add(text(n)); add(text(m) + m.get()); }
  if (i % 4001 === 0) { c.n = { was: i }; n.a = 'text ' + i; n.h = [i]; m.sum = new V(i, 1, 2); c.own = m; keep.push(c, n, m); }   // number fields that hold references later
  if (i % 9001 === 0) keep.push(r.count(i, true), r.slot(i, 7, false), r.nine('s' + i, i), r.made(A, 'k' + i));
}
out.push(h, sum.toFixed(4), keep.length);
for (const k of keep) out.push(text(k));
globalThis.result = out.join('\n');
