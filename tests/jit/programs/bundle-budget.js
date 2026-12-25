class Vec {
  constructor(x, y) { this.x = x; this.y = y; }
  static sub(a, b) { return new Vec(a.x - b.x, a.y - b.y); }
  dot(o) { return this.x * o.x + this.y * o.y; }
}
class Ray {
  constructor(p, d) { this.p = p; this.d = d; this.o = Vec.sub(d, d); }
}
function run(n) {
  let s = 0;
  for (let i = 0; i < n; i++) {
    const a = new Vec(i, 1), b = new Vec(2, i);
    const r = new Ray(a, Vec.sub(a, b));
    s += r.d.dot(r.p) + r.o.x;
  }
  return s;
}
print(run(300000));
