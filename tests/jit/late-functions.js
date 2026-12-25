// Code that was kept in a file is there before the classes it is about are made; what it reads ahead of its checks must be harmless.
var classes = [], s = 0;
function family(k) {
  class A { v(x) { return x + k; } get g() { return "A" + k; } }
  class B extends A { v(x) { return super.v(x) * 2; } get g() { return "B" + super.g; } }
  class C extends B { v(x) { return super.v(x) + 3; } get g() { return "C" + super.g; } }
  return [new A(), new B(), new C()];
}
function run(os, n) { var s = 0; for (var i = 0; i < n; i++) s += os[i % os.length].v(i) + os[2].g.length; return s; }
class None { v(x) { return x; } get g() { return "None"; } } var none = [new None(), new None(), new None()];
print(run(none, 500)); var f = family(1); print(run(f, 6000)); print(run(family(2), 6000), run(none, 500)); f[1].__proto__ = none[0]; print(run(f, 600), f[1].g, f[2].g);
