class P {
  #x = 1;
  #y = 2;
  constructor(x, y) { this.#x = x; this.#y = y; }
  #mag() { return this.#x * this.#x + this.#y * this.#y; }
  mag() { return this.#mag(); }
  static brand(o) { return o.#mag(); }
  static has(o) { return #x in o; }
  static hasMag(o) { return #mag in o; }
  static add(a, b) { return new P(a.#x + b.#x, a.#y + b.#y); }
}
function run() {
  let s = 0, thrown = 0, has = 0;
  for (let i = 0; i < 30000; i++) {
    const a = new P(i & 7, 1), b = new P(2, i & 3);
    const c = P.add(a, b);
    s += c.mag() + P.brand(a);
    if (P.has(c)) has++;
    if (i % 1000 === 999) {
      try { P.brand({}); } catch (e) { if (e instanceof TypeError) thrown++; }
      try { P.brand({ mag() { return 1; } }); } catch (e) { if (e instanceof TypeError) thrown++; }
      if (!P.has({}) && !P.hasMag({})) has += 1000;
    }
  }
  return s + ":" + thrown + ":" + has;
}

print(run());
