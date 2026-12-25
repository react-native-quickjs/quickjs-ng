class Fields { #x; #y = 5; static #n = 0; constructor(x) { this.#x = x; Fields.#n++; } sum() { return this.#x + this.#y; } static n() { return Fields.#n; } }
class Methods { #v; constructor(v) { this.#v = v; } #twice() { return this.#v * 2; } get() { return this.#twice() + 1; } }
function run(n) {
  var t = 0, i, f, m;
  for (i = 0; i < n; i++) { f = new Fields(i); m = new Methods(i); t = (t + f.sum() + m.get()) | 0; }
  return t + Fields.n();
}
globalThis.result = run(5000);
