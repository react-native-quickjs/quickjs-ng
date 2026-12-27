// In a direct eval, a variable or parameter that is called like the function expression around it hides the function's name.
import { assert } from "./assert.js";

assert((function y() { var y = 3; return eval('y'); })(), 3);
assert((function y() { var y = 3; return eval('typeof y'); })(), 'number');
assert((function y() { var y = 3; eval('y = 4'); return y; })(), 4);
assert((function y() { 'use strict'; var y = 3; eval('y = 4'); return y; })(), 4);
assert((function y() { var y = 3; return (() => eval('y'))(); })(), 3);
assert((function y() { var y = 3; return eval('eval("y")'); })(), 3);
assert((function* y() { var y = 3; yield eval('y'); })().next().value, 3);
assert((function y(y) { return eval('y'); })(5), 5);
assert((function y(a = eval('typeof y')) { var y = 3; return a + eval('y'); })(), 'function3');
assert((function y() { function y() { return 7; } return eval('y()'); })(), 7);
// nothing hides it
const f = function y() { return eval('y'); };
assert(f(), f);
assert(new Function('return (function y() { eval("y = 1"); return typeof y; })()')(), 'function');
assert((function y() { { let y = 1; assert(eval('y'), 1); } return typeof eval('y'); })(), 'function');
assert(new Function('return (function y() { eval("var y = 2"); return y; })()')(), 2);
assert(new Function('return (function y() { var y = 3; eval("var y; y++"); return y; })()')(), 4);
