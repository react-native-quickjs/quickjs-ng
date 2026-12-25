// objects are made in the shape that one of them, a prototype in the end, has; what refers to that one is made later than code that makes others
class P {
  #x; #y;
  constructor(x, y) { this.#x = x; this.#y = y; }
  next() { return new P(this.#y, this.#x + 1); }
  sum() { return this.#x + this.#y; }
}
const first = new P(1, 2);
let s = 0, p = first;
for (let i = 0; i < 3000; i++) { p = p.next(); if (Object.getPrototypeOf(p) !== P.prototype) throw new Error("another prototype at " + i); s += p.sum(); }
print(s);
const kid = Object.create(first);
const later = () => first.sum();
for (let i = 0; i < 3000; i++) s += later();
print(s, Object.getPrototypeOf(kid) === first);
