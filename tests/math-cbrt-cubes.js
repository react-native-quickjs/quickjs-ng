import { assert } from "./assert.js";

for (let i = -5000; i < 5000; i++)
    assert(Math.cbrt(i * i * i), i);
assert(Object.is(Math.cbrt(-0), -0), true);
assert(Math.cbrt(Infinity), Infinity);
assert(Math.cbrt(-Infinity), -Infinity);
assert(Math.cbrt(NaN), NaN);
assert(Math.abs(Math.cbrt(2) - 1.2599210498948732) < 1e-15, true);
assert(Math.cbrt(Number.MIN_VALUE) > 0, true);
