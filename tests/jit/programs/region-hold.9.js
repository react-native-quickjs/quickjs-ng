class N { val = 0; o = null; constructor(i) { this.val = i; } }
class Q { w = null; constructor(x) { this.w = x; } }
function mk(i) { const a = new N(i), b = new N(0); b.o = a; a.o = b; return a; }
class H {
  #v = null; n = 0;
  get gone() { this.#v = null; return 0; }
  fill(k) { this.#v = mk(k); }
  kill(d) { if (d > 0) return this.kill(d - 1); this.n = this.gone; return this.churn(40); }
  churn(d) { mk(-1000000); return d > 0 ? this.churn(d - 1) : 0; }
  use(y) { let s = 0; for (let i = 0; i < 2; i++) { s += this.kill(1) + y.val; } return s; }
  run(k) { let s = 0; for (let i = 0; i < 2; i++) { this.fill(k); s += this.use(this.#v); } return s; }
}
function main() { let t = 0; const h = new H(); for (let i = 0; i < 600; i++) t = (t + h.run(i)) | 0; return t; }
globalThis.result = main();
print(globalThis.result);
