function mk(i) { const a = { val: i, o: null }, b = { o: a }; a.o = b; return a; }
class H {
  #v = null; n = 0;
  make(k) { const e = new Array(this.n); const a = mk(k); this.#v = a; return a; }
  kill() { const e = new Array(this.n); this.#v = null; this.churn(); return e.length; }
  churn() { let z; for (let i = 0; i < 300; i++) z = mk(-1000000); return 0; }
  zero() { return 0; }
  run(k) { let s = 0; for (let i = 0; i < 2; i++) { const y = this.make(k + i); s += this.kill() + y.val + this.zero(); } return s; }
}
function main() {
  let t = 0;
  const h = new H();
  for (let i = 0; i < 600; i++) t = (t + h.run(i)) | 0;
  return t;
}
globalThis.result = main();
print(globalThis.result);
