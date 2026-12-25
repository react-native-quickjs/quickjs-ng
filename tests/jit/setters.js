// Stores that call a setter: of a class, of C code, of the object itself, several of one property, replaced while the code runs, and throwing.
function check(got, want, what) { if (got !== want) throw Error(what + ": " + got + " instead of " + want); }
class A { constructor() { this._x = 0; this.n = 0; } set x(v) { this._x = v * 2; } get x() { return this._x; } set log(v) { this.n++; if (v > 1e6) throw RangeError("big " + v); this.last = v; } }
class B extends A { constructor() { super(); this.b = 1; } }
class C extends A { constructor() { super(); this.c = 1; } set x(v) { this._x = v * 3; } get x() { return this._x; } }
class D { set y(v) { this.p = v; return { ignored: v }; } }
function put(o, v) { o.x = v; return o._x; }
function putTwo(o, v) { var keep = v + 1; o.x = v; o.log = keep; return keep + o._x; }
function putY(o, v) { var a = v, b = { v: v }; o.y = b; return a + b.v + o.p.v; }
var a = new A, b = new B, c = new C, d = new D, s = 0;
for (var i = 0; i < 30000; i++) { s += put(a, i); s += putTwo(b, i & 1023); s += putY(d, i & 7); }
check(s, 946021680, "one setter");
s = 0; for (var i = 0; i < 9000; i++) s += put(i % 3 === 0 ? a : i % 3 === 1 ? b : c, i);
check(s, 94492500, "three classes");
// a setter that throws, with a value kept across it
function thrower(o, v) { var before = "k" + v; try { o.log = v; } catch (e) { return before + e.message; } return before; }
for (var i = 0; i < 3000; i++) thrower(a, i);
check(thrower(a, 2e6), "k2000000big 2000000", "thrown"); check(thrower(a, 5), "k5", "after it"); check(a.last, 5, "last");
// replaced under the code
var oldn = a.n; Object.defineProperty(A.prototype, "x", { set(v) { this._x = -v; }, configurable: true });
check(put(a, 7), -7, "replaced"); check(put(b, 8), -8, "replaced for the subclass"); check(put(c, 2), 6, "its own stays");
delete A.prototype.x; a.x = 5; check(a.x, 5, "removed"); check(put(a, 9), -7, "plain now"); check(a.x, 9, "plain value");
// only a getter
var g = { get z() { return 1; } }; function sloppy(o, v) { o.z = v; return o.z; }
for (var i = 0; i < 2000; i++) { var r; try { r = sloppy(g, i); } catch (e) { r = 1; } check(r, 1, "no setter"); }
// the object's own setter, and one of many objects
function own(o, v) { o.w = v; return o.got; }
var o1 = { got: 0, set w(v) { this.got = v + 1; } }; s = 0;
for (var i = 0; i < 5000; i++) s += own(o1, i);
check(s, 12502500, "own setter");
function mk(k) { return { got: 0, set w(v) { this.got = v * k; } }; }
var many = [mk(1), mk(2), mk(3)]; s = 0; for (var i = 0; i < 6000; i++) s += own(many[i % 3], 1);
check(s, 12000, "own setters of several");
// C setters
var e = new Error("x"), ab = [1, 2, 3], re = /a/g, m = new Map; function proto(o, p) { o.__proto__ = p; return o.k; }
var p1 = { k: 1 }, p2 = { k: 2 }, box = {}; s = 0; for (var i = 0; i < 4000; i++) s += proto(box, i & 1 ? p1 : p2);
check(s, 6000, "__proto__");
var cyc = {}; p1.__proto__ = cyc; var err = ""; try { proto(cyc, p1); } catch (x) { err = x.name; } check(err, "TypeError", "a cycle");
// deep: a setter that stores through another one, inside a method built into a loop
class E1 { constructor() { this.v = 0; } set a(v) { this.b = v + 1; } set b(v) { this.v = v; } add(n) { for (var i = 0; i < n; i++) this.a = this.v + i; return this.v; } }
var q = new E1; for (var i = 0; i < 300; i++) q.add(20); check(q.v, 63000, "nested");
print("setters: ok");
