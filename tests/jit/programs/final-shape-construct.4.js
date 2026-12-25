var TRAIN = true; 
var lib = {};
(function () {
  class A { constructor(v) { this.a = v; this.a2 = v + 1; } }
  class B { constructor(v) { this.b = v; this.b2 = v + 1; } }
  class C { constructor(v) { this.c = v; this.c2 = v + 1; } }
  class D { constructor(v) { this.d = v; this.d2 = v + 1; } }
  class E { constructor(v) { this.e = v; this.e2 = v + 1; } }
  class F { constructor(v) { this.f = v; this.f2 = v + 1; } }
  lib.A = A; lib.B = B; lib.C = C; lib.D = D; lib.E = E; lib.F = F;
})();
var out = [], M = (function () {
  const A = lib.A, B = lib.B, C = lib.C, D = lib.D, E = lib.E, F = lib.F;
  function all(v) { return [new A(v), new B(v), new C(v), new D(v), new E(v), new F(v)]; }
  function run(n) { var s = 0, i, o; for (i = 0; i < n; i++) { o = all(i); s = (s + o[0].a + o[1].b2 + o[2].c + o[3].d2 + o[4].e + o[5].f2) | 0; } return s; }
  return { all: all, run: run };
})();
var i, a = 0;
for (i = 0; i < 40; i++) a = (a + M.run(1000)) | 0;
out.push("train " + a);
if (!TRAIN) {
  var show = function (name, f) { var r; try { f(); r = JSON.stringify(M.all(1)) + M.run(20); } catch (e) { r = e.constructor.name; } out.push(name + " " + r); };
  var note = function (name) { return { set(v) { if (seen.length < 9) seen.push(name + v); }, get() { return 7; }, configurable: true }; }, seen = [];
  show("same", function () {});
  show("a plain property on the prototype", function () { lib.A.prototype.a = 5; });
  show("it becomes a setter", function () { Object.defineProperty(lib.A.prototype, "a", note("a")); });
  show("a read-only one", function () { Object.defineProperty(lib.B.prototype, "b2", { value: 3, configurable: true }); });
  show("removed", function () { delete lib.B.prototype.b2; });
  show("a setter behind a plain property", function () { lib.C.prototype.c = 1; Object.defineProperty(Object.prototype, "c", note("c")); });
  show("which is deleted", function () { delete lib.C.prototype.c; });
  show("no setter", function () { delete Object.prototype.c; });
  show("another prototype of the prototype", function () { Object.setPrototypeOf(lib.D.prototype, { set d2(v) { seen.push("d" + v); } }); });
  show("a frozen prototype with the field", function () { lib.E.prototype.e = 0; Object.freeze(lib.E.prototype); });
  show("a proxy", function () { Object.setPrototypeOf(lib.F.prototype, new Proxy({}, { set(t, k, v, r) { seen.push(String(k)); return Reflect.defineProperty(r, k, { value: v + 1, enumerable: true, configurable: true, writable: true }); } })); });
  out.push(seen.slice(0, 60).join());
}
globalThis.result = out.join("\n");
