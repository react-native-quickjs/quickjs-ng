import { assert } from "./assert.js";

// sloppy code, which a module cannot have itself
(0, eval)(`(function (assert) {
assert((function (arguments = 7) { eval("arguments = 99"); return arguments; })(), 99);
assert((function (arguments = 7) { return eval("arguments"); })(), 7);
assert((function ({ arguments }, b = 1) { eval("arguments++"); return arguments; })({ arguments: 1 }), 2);
assert((function (arguments, b = 1) { return (() => eval("arguments"))(); })(3), 3);
assert((function (a = 7) { eval("arguments[0] = 5"); return arguments[0]; })(3), 5);
})`)(assert);
