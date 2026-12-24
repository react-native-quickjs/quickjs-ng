// A parameter is one variable for the defaults and the body, unless the body declares the name with `var`: then the body has its own, which starts with the parameter's value.
import { assert } from "./assert.js";

// written in the body, read by a function of the parameters, and the other way round
assert((function (a, f = () => a) { a = 100; return f(); })(1), 100);
assert(((a, f = () => a) => { a = 100; return f(); })(1), 100);
assert((function (a, f = (v) => { a = v; }) { f(5); return a; })(1), 5);
assert((function (a, f = () => a++) { f(); f(); a += 10; f(); return a; })(1), 14);
assert((function ({ a }, f = () => a) { a = 100; return f(); })({ a: 1 }), 100);
assert((function ([a, b = () => a]) { a = 7; return b(); })([1]), 7);
assert((function (f = () => r, ...r) { r = [9]; return f().join(); })(undefined, 1, 2), "9");
assert((function (a, b = a = 5) { return a; })(1), 5);
assert((function (a, b = (a = 5, 2)) { return a + b + arguments[0]; })(1), 8);
assert((function (a = 1, f = () => a) { for (let i = 0; i < 10; i++) a += i; return f() + a; })(), 92);
// through functions of the body
assert((function (a, f = () => a) { const g = (v) => { a = v; }; g(3); return f() + a; })(1), 6);
assert((function (a, f = (v) => { a = v; }) { const g = () => a; f(4); return g(); })(1), 4);
// each call has its own
const make = (n, get = () => n) => ({ get, up() { n++; } });
const x = make(1), y = make(10);
x.up(); x.up(); y.up();
assert([x.get(), y.get()].join(), "3,11");
// a `var` of the body
assert((function (a, f = () => a) { var a = 100; return f(); })(1), 1);
assert((function (a, f = () => a) { var a; return a + f(); })(1), 2);
assert((function (a, f = () => a) { { for (var a = 0; a < 5; a++); } return a + "," + f(); })(1), "5,1");
assert((function (a, f = (v) => { a = v; }) { var a; f(5); return a; })(1), 1);
assert((function (a, b = a = 5) { var a; return a; })(1), 5);
assert((function ({ a }, f = () => a) { var a = 100; return f(); })({ a: 1 }), 1);
assert((function (a, f = () => a) { var { a } = { a: 8 }; return a + f(); })(1), 9);
// a function of the body with the name of a parameter
assert((function (a, f = () => a) { function a() {} return typeof a + f(); })(1), "function1");
assert((function ({ a }, f = () => a) { function a() {} return typeof a + f(); })({ a: 1 }), "function1");
assert((0, function (a, f = () => a) { { function a() {} } return typeof a + f(); })(1), "number1");
assert((0, function ({ a }, f = () => a) { { function a() {} } return typeof a + f(); })({ a: 1 }), "number1");
// other kinds of functions
function* gen(a, f = () => a) { yield a; a = 2; yield f(); a++; return f(); }
assert([...gen(1)].join(), "1,2");
const o = { m(a, f = () => a) { a *= 2; return f(); }, set s([a, f = () => a]) { a = 6; this.r = f(); } };
assert(o.m(4), 8);
o.s = [1];
assert(o.r, 6);
class C { constructor(a, f = () => a) { a += "!"; this.v = f(); } }
assert(new C("c").v, "c!");
assert(new (class extends C { constructor(a, f = () => this.v + a) { super(a); a = 1; this.w = f(); } })("d").w, "d!1");
let done = 0;
(async (a, f = () => a) => { await null; a = 3; await null; done = f(); })(1).then(() => { if (done !== 3) throw new Error("async: " + done); });
// deletion, typeof and closures in loops see the same variable
assert((function (a, f = () => typeof a) { a = "s"; return f(); })(1), "string");
assert((function (a, f = () => a) { const l = []; for (const i of [1, 2, 3]) l.push(() => (a += i)); l.forEach((g) => g()); return f(); })(0), 6);
// an eval in a function of the body, and in the body
assert((function (a, f = () => a) { (() => { eval("a = 12"); })(); return a + f(); })(1), 24);
assert((function (a, f = (s) => eval(s)) { a = 5; return f("a"); })(1), 5);
