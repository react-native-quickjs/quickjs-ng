// `super.name` in methods, getters and constructors; the method replaced, removed and shadowed under the code; one method with several homes.
function check(got, want, what) { if (got !== want) throw Error(what + ": " + got + " instead of " + want); }
class A { constructor(v) { this.v = v; } size() { return this.v + 1; } get g() { return this.v * 2; } name() { return "A"; } }
class B extends A { size() { return super.size() * 10; } get g() { return super.g + 1; } name() { return "B" + super.name(); } }
class C extends B { size() { return super.size() + 5; } name() { return "C" + super.name(); } none() { return super.nothing; } }
function total(l) { var s = 0; for (var i = 0; i < l.length; i++) s += l[i].size() + l[i].g; return s; }
var l = [new A(1), new B(2), new C(3)];
for (var i = 0; i < 4000; i++) { check(total(l), 2 + 2 + 30 + 5 + 45 + 7, "sizes"); check(l[2].name() + l[2].none(), "CBAundefined", "names"); }
A.prototype.size = function () { return 100; }; check(total(l), 100 + 2 + 1000 + 5 + 1005 + 7, "replaced");
for (var i = 0; i < 2000; i++) check(l[2].size(), 1005, "replaced and compiled again");
B.prototype.name = function () { return "x"; }; check(l[2].name(), "Cx", "replaced in the middle"); delete B.prototype.name; check(l[2].name(), "CA", "removed");
A.prototype.nothing = 7; check(l[2].none(), 7, "one that came later");
function mixin(Base) { return class extends Base { size() { return super.size() + 1; } }; }
var many = [new (mixin(A))(1), new (mixin(B))(2), new (mixin(class { size() { return 3; } }))]; var s = 0;
for (var i = 0; i < 6000; i++) s += many[i % 3].size(); check(s, (101 + 1001 + 4) * 2000, "several homes");
var o = { __proto__: { m() { return "p" + this.n; } }, n: 1, m() { return "o" + super.m(); } }; for (var i = 0; i < 3000; i++) check(o.m(), "op1", "object literal");
Object.setPrototypeOf(o, { m() { return "q"; } }); check(o.m(), "oq", "another prototype");
var key = "m", d = { __proto__: { m() { return 1; }, k() { return 2; } }, f(n) { return super[n](); } }; for (var i = 0; i < 3000; i++) check(d.f(i & 1 ? "m" : "k"), i & 1 ? 1 : 2, "computed");
print("super-names: ok");
