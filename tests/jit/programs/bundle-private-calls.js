class Vec {
  #x;
  #y;
  constructor(x, y) { this.#x = x; this.#y = y; }
  get x() { return this.#x; }
  get y() { return this.#y; }
  #dot(o) { return this.#x * o.#x + this.#y * o.#y; }
  #len2() { return this.#dot(this); }
  len2() { return this.#len2(); }
  static add(a, b) { return new Vec(a.x + b.x, a.y + b.y); }
}
class Base {
  #p;
  constructor(p) { this.#p = p; }
  get pos() { return this.#p; }
  area() { return 0; }
}
class Circle extends Base {
  #r;
  constructor(p, r) { super(p); this.#r = r; }
  area() { return this.pos.len2() * this.#r; }
}
class Box extends Base {
  #w;
  constructor(p, w) { super(p); this.#w = w; }
  area() { return this.pos.x * this.#w; }
}
class Scene {
  #shapes;
  constructor(shapes) { this.#shapes = shapes; }
  get shapes() { return this.#shapes; }
}
function run() {
  const scene = new Scene([new Circle(new Vec(1, 2), 3), new Box(new Vec(4, 5), 6)]);
  const o = { sc: scene };
  let s = 0;
  for (let i = 0; i < 30000; i++) {
    const v = Vec.add(new Vec(i, 1), new Vec(1, 2));
    s += v.len2() % 7;
    const sh = scene.shapes[i & 1];
    s += sh.area() + o.sc.shapes.length + sh.pos.x;
  }
  return s;
}

print(run());
