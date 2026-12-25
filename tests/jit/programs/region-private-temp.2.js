class V {
  #x = 0; #y = 0;
  constructor(x, y) { this.#x = x; this.#y = y; }
  static sub(a, b) { return new V(a.#x - b.#x, a.#y - b.#y); }
  static mul(a, k) { return new V(a.#x * k, a.#y * k); }
  flip() { this.#y *= -1; }
  #m() { return this.#x * 3 + this.#y; }
  sum() { return this.#m(); }
}
class C {
  #pos; #s; #e; #u;
  constructor() { this.#pos = new V(0.5, 7.25); this.#s = new V(1.5, 2.5); this.#e = new V(3.25, 0.5); this.#u = new V(0.25, 1.75); }
  odd() { this.#pos = new V("0.5", 7.25); }
  ray(n) {
    let t = 0;
    for (let i = 0; i < n; i++) {
      const p = V.sub(this.#s, V.sub(V.mul(this.#e, i * 0.5), V.mul(this.#u, i * 0.25)));
      p.flip();
      const d = V.sub(p, this.#pos);
      t += d.sum() + p.sum();
    }
    return t;
  }
}
function main() {
  const c = new C();
  let t = 0;
  for (let i = 0; i < 400; i++) t += c.ray(10 + (i & 3));
  c.odd();
  return t + c.ray(10);
}
globalThis.result = main();
if (typeof print === 'function') print(globalThis.result);
