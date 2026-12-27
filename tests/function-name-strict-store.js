import { assert, assertThrows } from "./assert.js";

/* a store to the name of a function expression throws where the storing code is strict, wherever the function itself is */
const f1 = (0, eval)("(function f() { return function () { 'use strict'; f = 1; }; })");
assertThrows(TypeError, f1());
const f2 = (0, eval)("(function f() { return function () { 'use strict'; f += 1; }; })");
assertThrows(TypeError, f2());
const f3 = (0, eval)("(function f() { eval(\"'use strict'; f = 1\"); })");
assertThrows(TypeError, f3);
/* sloppy code leaves it as it is */
const f4 = (0, eval)("(function f() { f = 1; (() => { f = 2; })(); return f; })");
assert(f4(), f4);

/* what a Function constructor makes has a name, but no binding of it */
assert(Function("return typeof anonymous")(), "undefined");
assert(Function("return (() => typeof anonymous)()")(), "undefined");
assert(Function("").name, "anonymous");
const named = Function("return function g() { return typeof g; }")();
assert(named(), "function");
