class Vec {
  constructor(x, y) { this.x = x; this.y = y; }
  static sub(a, b) { return new Vec(a.x - b.x, a.y - b.y); }
  dot(o) { return this.x * o.x + this.y * o.y; }
}
class Ray { constructor(p, d) { this.p = p; this.d = d; this.o = Vec.sub(d, d); } }
var NS = { Ray: Ray, Vec: Vec };
function run(n) { let s = 0; for (let i = 0; i < n; i++) { const a = new Vec(i, 1), b = new Vec(2, i); const r = new Ray(a, Vec.sub(a, b)); s += r.d.dot(r.p) + r.o.x; } return s; }
function runNs(n) { let s = 0; for (let i = 0; i < n; i++) { const a = new NS.Vec(i, 1), b = new NS.Vec(2, i); const r = new NS.Ray(a, NS.Vec.sub(a, b)); s += r.d.dot(r.p) + r.o.x; } return s; }
var out = [], swap = false;
function pick(a, b) { if (swap) { swap = false; Late = Vec; } return Vec.sub(a, b); }
var Late = class { constructor(p, d) { this.x = p.x + 1000; this.y = d.y; } };
function runLate(n) { let s = 0; for (let i = 0; i < n; i++) { const a = new Vec(i, 1); const r = new Late(a, pick(a, a)); s += r.x === a ? 1 : r.x; } return s; }
out.push(run(3000), run(1), runNs(3000), runNs(1), runLate(3000));
swap = true; out.push(runLate(2));
globalThis.result = out.join('\n');
