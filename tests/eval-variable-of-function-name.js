// A variable that eval makes in a function comes before the name of the function expression, which is outside of it.
import { assert } from "./assert.js";

const run = (s) => new Function(`return ${s}`)();

assert(run("(function f() { eval('var f'); return f; })()"), undefined);
assert(run("(function f() { eval('var f = 1'); f++; return f; })()"), 2);
assert(run("(function f() { eval('var f'); f = 3; return eval('f'); })()"), 3);
assert(run("(function f() { eval('function f() { return 4; }'); return f(); })()"), 4);
assert(run("(function f() { eval('var f = 5'); return (() => f)(); })()"), 5);
assert(run("(function f() { eval('var f = 5'); (() => { f = 6; })(); return f; })()"), 6);
assert(run("(function f() { eval('var f = 1'); return delete f && typeof f; })()"), "function");
assert(run("(function f(a = eval('var f = 7'), b = f) { return b; })()"), 7);
assert(run("(function f() { eval('var g = 1'); f = 2; return typeof f; })()"), "function");
assert(run("(function f() { eval(''); return typeof f; })()"), "function");
assert(run("(function f(x) { if (x) eval('var f = 8'); return typeof f; })(0)"), "function");
// the name itself keeps its value, also from code of eval in a function inside
assert(run("(function f() { (function () { eval('f = 1'); })(); return typeof f; })()"), "function");
assert(run("(function f(a = 1) { (() => { eval('f = 1'); })(); return typeof f; })()"), "function");
assert(run("(function f() { 'use strict'; return (() => { try { eval('f = 1'); } catch (e) { return e.name; } })() + typeof f; })()"), "TypeErrorfunction");
