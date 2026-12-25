class V { constructor(x, y) { this.x = x; this.y = y; } dot(o) { return this.x * o.x + this.y * o.y; } }
class M {
  constructor(g) { this.g = g; this.k = 2; }
  light(n, h) { const w = Math.max(n.dot(h), 0) ** this.g; return new V(w * h.x, w * 3); }
  low(n, h) { const w = Math.min(n.dot(h), 0.25); return new V(w, Math.min(w, -0)); }
  sq(n) { const a = n.x ** 2, b = n.y ** -1, c = 2 ** n.x, d = 10 ** (this.g + 1); return new V(a + b, c + d); }
  two(n) { const a = 2 ** n.x, b = 2 ** n.y; return new V(a * 0.75, b + a); }
  half(n) { const a = n.x ** -1; return new V(a * 0.75, a - n.y); }
  square(n) { const a = n.x ** 2, b = n.y ** 2; return new V(a + 0.25, a * b); }
  root(n) { const a = n.x ** 0.5, b = n.y ** 3; return new V(a, b); }
  gen(n, e) { const p = n.x ** e; return new V(p, p * 2); }
  ints(i) { const p = (i & 7) ** (i & 3), q = this.k ** (i & 31); return new V(p, q); }
}
const out = [], m = new M(12.5);
const f = new Float64Array(1), u = new Uint32Array(f.buffer);
let h = 0;
const bits = (v) => { f[0] = v; if (v !== v) { h = (h * 31 + 7) | 0; return; } h = (h * 31 + u[0]) | 0; h = (h * 31 + u[1]) | 0; };
let s = 12345;
const rnd = () => { s = (s * 1103515245 + 12345) & 0x7fffffff; return s / 0x7fffffff; };
function run(n) {   // the last bit of every result counts
  for (let i = 0; i < n; i++) {
    const a = new V(rnd() * 40 - 20, rnd() * 3 + 0.1), b = new V(rnd() - 0.5, rnd());
    let r = m.light(a, b); bits(r.x); bits(r.y);
    r = m.low(a, b); bits(r.x); bits(r.y);
    r = m.sq(a); bits(r.x); bits(r.y);
    r = m.two(a); bits(r.x); bits(r.y);
    r = m.half(a); bits(r.x); bits(r.y);
    r = m.square(a); bits(r.x); bits(r.y);
    r = m.root(b); bits(r.x); bits(r.y);
    r = m.gen(b, i & 7); bits(r.x); bits(r.y);
    r = m.ints(i); bits(r.x); bits(r.y);
  }
}
run(60000); out.push(h);
const show = (v) => Object.is(v, -0) ? '-0' : typeof v === 'number' ? String(v) : typeof v + ':' + String(v);
const vals = [0, -0, 1, -1, 2, 0.5, -0.5, NaN, Infinity, -Infinity, 1e308, 5e-324, 2147483647, -2147483648, 3];
for (const x of vals) for (const e of vals) { const r = m.gen(new V(x, 0), e); out.push(show(r.x) + ' ' + show(r.y)); }
for (const x of vals) for (const y of vals) { m.g = 1; const l = m.light(new V(x, 0), new V(1, y)), w = m.low(new V(x, y), new V(1, 1)); out.push([l.x, l.y, w.x, w.y].map(show).join(' ')); }
for (const x of vals) { const q = m.two(new V(x, x)), r = m.half(new V(x, x)), t = m.square(new V(x, x)); out.push([q.x, q.y, r.x, r.y, t.x, t.y].map(show).join(' ')); }
for (const x of vals) { const q = m.sq(new V(x, x)), r = m.root(new V(x, x)); out.push([q.x, q.y, r.x, r.y].map(show).join(' ')); }
let calls = 0;
for (const x of ['3', null, undefined, true, { valueOf() { calls++; return 4; } }, 5n, 'x', [6]]) { try { const r = m.gen(new V(x, 0), 2); out.push(show(r.x) + ' ' + show(r.y)); } catch (e) { out.push(e.name); } try { const r = m.light(new V(x, 0), new V(1, 1)); out.push(show(r.x)); } catch (e) { out.push(e.name); } }
try { out.push(show(m.gen(new V(3n, 0), 4n).x)); } catch (e) { out.push(e.name); }
out.push(calls);
const M0 = Math.max; Math.max = () => 42; m.g = 2; out.push(show(m.light(new V(1, 1), new V(1, 1)).x)); Math.max = M0; out.push(show(m.light(new V(1, 1), new V(1, 1)).x));
globalThis.result = out.join('\n');
