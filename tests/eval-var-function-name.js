import { assert } from "./assert.js";

// sloppy code, which a module cannot have itself
(0, eval)(`(function (assert) {
assert((function f() { eval("var f = 100"); f = 200; return f; })(), 200);
assert((function f() { eval("var f = 100"); return f; })(), 100);
assert((function f() { eval("var f = 100"); return (() => { f++; return f; })(); })(), 101);
assert((function f() { eval("var f = 100"); return eval("f = 5; f"); })(), 5);
assert(typeof (function f() { eval("var g = 100"); f = 200; return f; })(), "function");
assert(typeof (function f() { eval("var f = 1"); return delete f && f; })(), "function");
assert((function f(a = eval("var f = 3"), b = f) { return b; })(), 3);
})`)(assert);
