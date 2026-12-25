class K {
  a = 1;
  #x = 10;
  #y = 20;
  constructor(i) { this.i = i; }
  static sum(o) { return o.#x + o.#y; }
  static bump(o) { o.#x = o.#x + 1; }
  x() { return this.#x; }
}

function run() {
  let s = 0, thrown = 0;
  for (let i = 0; i < 30000; i++) {
    const o = new K(i);
    s += K.sum(o);
    K.bump(o);
    s += o.x();
    if (i % 1000 === 999) {
      delete o.a;
      s += K.sum(o);
      K.bump(o);
      s += o.x();
      try { K.sum({}); } catch (e) { if (e instanceof TypeError) thrown++; }
      try { K.bump({ a: 1, x: 2, y: 3 }); } catch (e) { if (e instanceof TypeError) thrown++; }
    }
  }
  return s + ":" + thrown;
}

print(run());
