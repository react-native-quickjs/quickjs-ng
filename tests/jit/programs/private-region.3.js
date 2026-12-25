let gets = 0;
class Mat {
  #gloss; #amb;
  static #def = 7;
  static #live = 1;
  #d = Mat.#def;
  #l = Mat.#live;
  constructor(g, a) { this.#gloss = g; this.#amb = a; }
  get gloss() { return this.#gloss; }
  get amb() { return this.#amb; }
  sum() { return this.#d + this.#l; }
  static bump() { Mat.#live = Mat.#live + 1; }
}
class Shape {
  #m;
  constructor(m) { this.#m = m; }
  get mat() { return this.#m; }
  get counted() { gets++; return this.#m; }
  #twice(v) { return v + v; }
  run(o) { return this.#twice(this.mat.gloss) + o.mat.amb + this.counted.gloss + Math.max(this.mat.gloss, o.mat.gloss); }
  static call(o) { return o.#twice(1); }
}
/* private names the constructor of the built class does not hold itself: inherited ones, and one only a method uses */
class Base { #p = null; constructor(p) { this.#p = p; } get p() { return this.#p; } }
class Sub extends Base { #r = 0; constructor(p, r) { super(p); this.#r = r; } get r() { return this.#r; } }
class Count { #n = 0; bump(v) { this.#n = this.#n + v; return this.#n; } }
/* private methods expanded at their calls: a builtin call after several private reads, an exit from inside the body (a field
   turns into a string), and a foreign receiver, whose TypeError comes before the argument is evaluated */
let sides = 0;
class Vec {
  #x; #y;
  constructor(x, y) { this.#x = x; this.#y = y; }
  set(x) { this.#x = x; }
  #mag() { return Math.sqrt((this.#x * this.#x) + (this.#y * this.#y)); }
  #plus(v) { return this.#x + v; }
  len() { return this.#mag(); }
  plus(v) { return this.#plus(v); }
  static plusOf(o) { return o.#plus(++sides); }
}
/* another class with the same field names and its own brand */
class Other { #x = 1; #y = 2; #mag() { return 0; } #plus(v) { return v; } len() { return this.#mag() + this.#plus(this.#x + this.#y); } }
function foreignPlain() { try { Vec.plusOf({}); } catch (e) { if (e instanceof TypeError) return 1; } return 0; }
function foreignBranded() { try { Vec.plusOf(new Other()); } catch (e) { if (e instanceof TypeError) return 1; } return 0; }
function vecs() {
  const v = new Vec(3, 4), w = new Vec(6, 8);
  let s = 0, t = "", thrown = 0;
  for (let i = 0; i < 2000; i++) {
    const x = i & 1 ? v : w;
    s += x.len() + x.plus(1) + Vec.plusOf(x);
    if (i % 500 === 499) {
      v.set("3"); s += v.len(); t += v.plus(1); v.set(3);
      thrown += foreignPlain() + foreignBranded();
    }
  }
  return [s, t, thrown, sides];
}
function run() {
  let s = 0, thrown = 0;
  const a = new Shape(new Mat(3, 1)), b = new Shape(new Mat(5, 2));
  /* a receiver whose second read is on an object of another shape: the region leaves at the second link */
  const odd = { mat: { extra: 0, gloss: 11, amb: 13 } };
  for (let i = 0; i < 40000; i++) {
    s += a.run(i % 500 === 499 ? odd : b) + Shape.call(a);
    const m = new Mat(i & 3, i & 1);
    s += m.sum();
    const x = new Sub(i & 7, 2), c = new Count();
    s += x.p + x.r + c.bump(i & 3);
    if (i % 1000 === 999) {
      Mat.bump();
      try { Shape.call(odd); } catch (e) { if (e instanceof TypeError) thrown++; }
    }
  }
  return s + ":" + thrown + ":" + gets;
}

print(run());
let vs;
for (let k = 0; k < 40; k++) vs = vecs();
print(vs.join(":"));
