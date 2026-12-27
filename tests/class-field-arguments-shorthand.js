import { assert, assertThrows } from "./assert.js";

for (const text of ["class T { a = {arguments} }", "class T { static a = () => ({arguments}) }", "class T { static { ({arguments}); } }", "class T { a = arguments }"])
    assertThrows(SyntaxError, () => (0, eval)(text));
const T = (0, eval)("(class { a = function () { return {arguments}; } })");
assert(new T().a(1, 2).arguments.length, 2);
