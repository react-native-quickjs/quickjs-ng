import { assert } from "./assert.js";

/* a square is the double nearest to it, by the operator, by Math.pow and as a constant */
let v = -2136409968;
assert(v ** 2, v * v);
assert(v ** 2, 4564247551369761000);
assert(Math.pow(v, 2), v * v);
assert((-2136409968) ** 2, 4564247551369761000);
let bad = 0;
for (let i = 1; i < 20000; i++) {
    const x = i * 10733, y = i * 1.0733;
    if (x ** 2 !== x * x || y ** 2 !== y * y || Math.pow(x, 2) !== x * x)
        bad++;
}
assert(bad, 0);
assert((-Infinity) ** 2, Infinity);
assert(NaN ** 2, NaN);
assert(Object.is((-0) ** 2, 0), true);
assert(1e200 ** 2, Infinity);
