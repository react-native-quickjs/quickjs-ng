// `super.name` in methods: methods, getters and values of the parent class and of those above it, and what changes about them later.
var log = typeof console !== "undefined" ? console.log : print, out = [];
class A { constructor() { this.n = 1; } m(x) { return x + 1; } get g() { return this.n; } get h() { return "A.h"; } static s(x) { return x + "A"; } set p(v) { this.n = v; } }
class B extends A { k(x) { return x * 2; } get h() { return super.h + "B"; } }
class C extends B { m(x) { return super.m(x) + super.g + super.k(x); } get h() { return super.h + "C"; } static s(x) { return super.s(x) + "C"; } un() { return super.nothing; } len() { return super.toString.length + typeof super.constructor; } put(v) { super.p = v; return super.g; } }
class D extends C { m(x) { var f = () => super.m(x); return f() + (x > 3 ? super.m(x) : 0); } key(k) { return super[k]; } }
var c = new C, d = new D, o = { __proto__: { v: 5, f() { return this.w; } }, w: 6, f() { return super.f() + super.v; } };
function run(n) { var s = 0; for (var i = 0; i < n; i++) { s += c.m(i); s += d.m(i); s += o.f(); s += c.put(i & 7); } return s; }
function other() { return [c.h, d.h, C.s("x"), D.s("y"), c.un(), c.len(), d.key("h"), d.key("g"), o.f()].join(); }
for (var q = 0; q < 60; q++) { out.push(run(50)); if (q % 20 === 0) out.push(other()); }
A.prototype.m = function (x) { return x + 100; }; out.push(run(50), other());
Object.defineProperty(A.prototype, "g", { get() { return this.n + 1000; }, configurable: true }); out.push(run(50));
B.prototype.m = function (x) { return -x; }; out.push(run(50));                       // a method now nearer than the one that was found
B.prototype.nothing = "something"; out.push(other());
Object.defineProperty(B.prototype, "g", { value: 7, configurable: true }); out.push(run(50));
Object.defineProperty(B.prototype, "g", { get() { throw new Error("g"); }, configurable: true }); try { run(5); } catch (e) { out.push(e.message); }
delete B.prototype.g; delete B.prototype.m; out.push(run(50));
Object.setPrototypeOf(C.prototype, { m: x => 0.5, g: 1, k: x => 2, h: "new", p: 0 }); out.push(run(50), other());
Object.setPrototypeOf(o, { v: 1, f() { return 2; } }); out.push(run(50));
log(out.join("\n"));
