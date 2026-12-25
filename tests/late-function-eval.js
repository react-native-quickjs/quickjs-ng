/* A function whose names a direct eval or a `with` around it can change finds them as when it is parsed with the source. */
import { assert } from "./assert.js";

const run = (body) => (0, eval)("(function () { var a = 'outer'; " + body + " })()");

/* the static fields and the computed names of a class are in a function of their own */
assert(run(`return new (class { static x = eval("var a = 'in'; () => { return a; }"); m() { return a; } })().m();`), "outer");
assert(run(`const C = class { static g = eval("a = 'set'"); static f = function () { return a; }; }; return C.f();`), "set");
assert(run(`const C = class { h = eval("1") + a; k = function () { return a; }; }; return new C().h + new C().k();`), "1outerouter");
/* parameters, a function beside the eval, and one that is called before it */
assert(run(`function f(x = eval("var a = 'param'; 2"), g = function () { return a; }) { return g() + x; } return f();`), "param2");
assert(run(`function f() { function g() { return function () { return a; }; } const before = g()(); eval("var a = 'eval'"); return before + g()(); } return f();`), "outereval");
assert(run(`const o = { a: "with" }; let g; with (o) { g = function () { return function () { return a; }; }; } const x = g()(); delete o.a; return x + g()();`), "withouter");
/* many of them */
let many = "";
for (let i = 0; i < 40; i++)
    many += `function f${i}() { eval("var a = ${i}"); function g() { return a; } return g(); } `;
assert(run(many + "return f0() + f17() + f39() + a;"), "56outer");
