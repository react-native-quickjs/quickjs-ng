// A function with parameter expressions: a use of a variable before its initialization is an error, in the parameters, in the body and from functions of both.
import { assert } from "./assert.js";

function result(f) { try { return String(f()); } catch (e) { return e.name; } }
const R = "ReferenceError";
// a name in the parameters means a variable around the function, not the one of the body
assert(result(() => { const g = (x = () => y) => { var y = 3; return x(); }; const r = g(); let y = 1; return r; }), R);
assert(result(() => { const g = (x = () => typeof y) => { function y() {} return x(); }; const r = g(); let y = 1; return r; }), R);
assert(result(() => { const g = (x = () => y) => { let y = 3; return x(); }; const r = g(); let y = 1; return r; }), R);
assert(result(() => { const g = (x = () => y) => x(); const r = g(); let y = 1; return r; }), R);
assert(result(() => { const g = (x = () => y) => { var y = 3; return x(); }; let y = 1; return g(); }), "1");
assert(result(() => { const g = (x = class { static v = () => y; }) => { var y = 3; return x.v(); }; const r = g(); let y = 1; return r; }), R);
assert(result(() => { const g = (x = (z = () => y) => z()) => { var y = 3; return x(); }; const r = g(); let y = 1; return r; }), R);
// the parameters
assert(result(() => ((a = b, b = 1) => a)()), R);
assert(result(() => ((a = a) => a)()), R);
assert(result(() => ((a = (() => b)(), b = 1) => a)()), R);
assert(result(() => ((a = () => b, b = 1) => a())()), "1");
assert(result(() => ((a = () => { b = 5; }, b = 1) => { a(); return b; })()), "5");
assert(result(() => (([a = b, b] = []) => a)()), R);
assert(result(() => (({ a = () => b, b = 2 }) => a())({})), "2");
assert(result(() => ((a = typeof b, b = 1) => a)()), R);
assert(result(() => ((a = 1, b = a, c = () => a + b) => { a = 10; return c(); })()), "11");
// the body
assert(result(() => ((a = 1) => { const f = () => z; const r = f(); let z = 1; return r; })()), R);
assert(result(() => ((a = 1) => { const f = () => z; let z = a; return f(); })()), "1");
assert(result(() => ((a = 1) => { { const f = () => a; const r = f(); let b = a; { let a = b + 1; return r + f() + a; } } })()), "4");
assert(result(() => ((a = 1) => { { a; let r = a2; let a2 = 1; return r; } })()), R);
assert(result(() => ((a = 1) => { for (let i = 0; i < 2; i++) { if (i) return v; let v = 1; a += v; } })()), R);
assert(result(() => ((a = 1) => { switch (a) { case 0: let q = 1; case 1: return q; } })()), R);
assert(result(() => ((a = () => f()) => { function f() { return 1; } return a(); })()), R);
assert(result(() => ((a = 1) => { return h(); let u = 1; function h() { return u; } })()), R);
assert(result(() => ((a = 1) => { let u = a + 1; return h(); function h() { return u; } })()), "2");
// calls while the parameters are set up
function* gen(a = 1, b = () => a) { let s = b(); a = 5; yield s; yield b(); }
assert([...gen()].join(), "1,5");
assert(result(() => { class A { constructor(a = 1, f = () => this.k + a) { const g = () => w; this.k = 2; a = 3; let w = f(); return { v: g() }; } } return new A().v; }), "5");

// a function without parameter expressions: a hoisted function that is called before the variable it reads
function plainEarly() { let e; try { f(); } catch (x) { e = x.name; } let x = 1; function f() { return x; } return e + f(); }
function innerEarly(a, b = 1) { let e; try { f(); } catch (x) { e = x.name; } let x = a + b; function f() { return x; } return e + f(); }
for (let k = 0; k < 300; k++) {
    assert(plainEarly(), "ReferenceError1");
    assert(innerEarly(k), "ReferenceError" + (k + 1));
}
