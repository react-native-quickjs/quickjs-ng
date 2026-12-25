// Stores that one instruction makes together, and reads that follow each other, each have a place of their own in an error's stack,
// also when compiled code runs them.
const print = globalThis.print ?? console.log;
let boom = 0;
class P {
  set x(v) { if (boom === 1) throw new Error("x"); this._x = v; }
  set y(v) { if (boom === 2) throw new Error("y"); this._y = v; }
  set z(v) { if (boom === 3) throw new Error("z"); this._z = v; }
  get g() { if (boom === 4) throw new Error("g"); return this; }
  get h() { if (boom === 5) throw new Error("h"); return this; }
}
function store3(o, a) {
  o.x = a;
  o.y = a;
  o.z = a;
}
function store2(o, a) {
  o.x = a;
  o.y = a;
}
function read(o) {
  return o
    .g
    .h
    ._x;
}
function plain(o, a) {
  o.p = a;
  o.q = a;
  o.r = a;
}
class C {
  constructor(v) { this.v = v; }
}
function without(k) { return k ? C(1) : new C(1).v; }
function where(f, ...a) {
  try { f(...a); return "ok"; }
  catch (e) { return e.name + " " + String(e.stack).split("\n").filter(l => /:\d+/.test(l)).slice(0, 3).map(l => l.trim().replace(/\(.*\//, "(")).join(" | "); }
}
const p = new P(), fz = Object.freeze({ p: 1, q: 2, r: 3 }), half = {};
Object.defineProperty(half, "p", { value: 1, writable: true });
Object.defineProperty(half, "q", { set(v) { if (boom === 6) throw new Error("q"); } });
for (let i = 0; i < 6000; i++) {
  boom = 0;
  store3(p, i); store2(p, i); read(p); plain({ p: 0, q: 0, r: 0 }, i); without(0);
  if (i % 1500 === 1499) {
    for (boom = 1; boom <= 5; boom++) print(i, boom, where(store3, p, i), where(store2, p, i), where(read, p));
    boom = 6;
    print(where(plain, half, i), where(plain, null, i), where(read, null), where(without, 1));
  }
}
