function mk(i) { const a = { val: i, o: null }, b = { o: a }; a.o = b; return a; }
class H {
  #v = null; n = 0;
  fill(k) { const e = new Array(this.n); this.#v = mk(k); return e.length; }
  kill() { const e = new Array(this.n); this.#v = null; this.churn(); return e.length; }
  churn() { let z; for (let i = 0; i < 300; i++) z = mk(-1000000); return 0; }
  use(y) { let s = 0; const z = y; y = null; for (let i = 0; i < 2; i++) { s += this.kill() + z.val; } return y === null ? s : 0; }
  run(k) { let s = 0; for (let i = 0; i < 2; i++) { this.fill(k + i); s += this.use(this.#v); } return s; }
}
function main() {
  let t = 0;
  const h = new H();
  for (let i = 0; i < 600; i++) t = (t + h.run(i)) | 0;
  return t;
}
globalThis.result = main();
print(globalThis.result);
