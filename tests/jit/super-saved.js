// A getter found through `super`, in code that is saved and read back.
class A { get g() { return this.k + 1; } } class B extends A { get g() { return super.g * 2; } }
var o = new B, t = 0; o.k = 5; function f(o) { return o.g; } for (var i = 0; i < 5000; i++) t += f(o); (typeof print == "function" ? print : console.log)(t);
