// The `length` of a function does not count a rest parameter, whether it is a name or a pattern.
import { assert } from "./assert.js";

assert((function (...r) {}).length, 0);
assert((function (...[a, b]) {}).length, 0);
assert((function (...{ length }) {}).length, 0);
assert((function (x, ...[a, b]) {}).length, 1);
assert((function (x, { y }, ...{ length }) {}).length, 2);
assert((function (x, y = 1, ...[a]) {}).length, 1);
assert(((x, ...[a]) => a).length, 1);
assert({ m(...[a]) {} }.m.length, 0);
assert(class { constructor(x, ...[a]) {} }.length, 1);
assert((function (x, ...[a, b]) { return [x, a, b].join(); })(1, 2, 3, 4), "1,2,3");
