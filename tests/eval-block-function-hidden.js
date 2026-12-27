import { assert, assertThrows } from "./assert.js";

// sloppy code, which a module cannot have itself
(0, eval)(`(function (assert, assertThrows) {
assert((() => { { function arguments() {} } return typeof arguments; })(), "function");

assert(((a = eval("{ function b() {} }; 1"), b = 2) => a + b)(), 3);
assert((function (a = eval("{ function c() {} } typeof c"), b) { return a + typeof c; })(), "functionfunction");
assert((function () { let f = 1; { eval("{ function f() {} }"); } return f; })(), 1);
assert((function (f) { eval("{ function f() {} }"); return typeof f; })(1), "function");
assertThrows(SyntaxError, () => { let f; { eval("var f"); } });
})`)(assert, assertThrows);
