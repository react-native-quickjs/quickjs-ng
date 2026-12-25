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
/* every kind of function that holds both an eval and another function: only that one is parsed again */
const inner = "function g() { return function () { return a; }; } eval(\"var a = 'in'\");";
assert(run(`const f = function me(p, q) { ${inner} return g()() + p + q + typeof me + me.name + me.length; }; return f(1, 2) + a;`), "in12functionme2outer");
assert(run(`const f = (p) => { ${inner} return g()() + p; }; return f(1) + a + f.name;`), "in1outerf");
assert(run(`const f = p => (function () { return eval("p") + a; })(); return f(1);`), "1outer");
assert(run(`function* f(p) { ${inner} yield g()(); yield p; } return [...f(3)].join() + a;`), "in,3outer");
assert(run(`const o = { m(p) { ${inner} return g()() + p; }, get v() { ${inner} return g()(); }, ["c" + a](p = 4) { ${inner} return g()() + p; } }; return o.m(1) + o.v + o.couter() + a;`), "in1inin4outer");
assert(run(`class B { constructor() { this.b = 1; } n() { return "n"; } } class A extends B { f = 5; #p = 6; constructor(p) { super(); const g = () => this.#p + p; eval("p = 7"); this.r = g(); } m() { const g = () => super.n() + this.#p; return eval("g()") + g(); } static { const g = () => this.name; A.s = eval("g()"); } } const x = new A(1); return [x.r, x.b, x.f, x.m(), A.s, A.length].join();`), "13,1,5,n6n6,A,1");
assert(run(`function f() { "use strict"; function g() { return typeof a + this; } eval("var a = 1"); return g(); } return f();`), "stringundefined");
assert(run(`function f() { { function h() { return a; } } ${inner} { function k() { return g()() + h(); } } return k(); } return f() + a;`), "ininouter");
/* one in another, functions that are not concerned beside them, and what follows is read as before */
assert(run(`function o1() { function s() { return a; } function i() { function t() { return a; } eval("var a = 'i'"); return t(); } eval("var a = 'o'"); return s() + i(); } function p() { return a; } return o1() + p() + \`\${a}\`;`), "oiouterouter");
assert(run(`function f() { function g() { return a; } with ({ a: 2 }) { var r = (function () { return a; })(); } return r + g(); } return f() / 2 + "/" + /a/g.source;`), "NaN/a");
/* its text, its errors and their places */
const text = "function f(p) { function g() { return p; } return eval('g()'); }";
assert(run(text + " return f.toString();"), text);
let stack = "";
try {
    (0, eval)("\n\n  function f() { function g() { null.x; }\n eval('1'); g(); }\n f();");
} catch (e) {
    stack = e.stack;
}
assert(/:3:\d+/.test(stack) && /:4:\d+/.test(stack) && /:5:\d+/.test(stack), true, stack);
for (const bad of ["function f() { function g() { } eval('1'); let x; let x; }", "function f() { function g() { } eval('1'); ", "(p) => { function g() { } eval('1'); return }}"]) {
    let name = "";
    try { (0, eval)(bad); } catch (e) { name = e.name; }
    assert(name, "SyntaxError");
}
