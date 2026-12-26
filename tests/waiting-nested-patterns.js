// Patterns inside the defaults of patterns: the time to compile them grows with their number, and does not double with each level.
import { assert } from "./assert.js";

const LEVELS = 60;
const evaluate = eval;

function nest(first, wrap) {
    let text = first;
    for (let i = 0; i < LEVELS; i++)
        text = wrap(text);
    return evaluate(`(function (x, y) { (${text}); return x; })`);
}

assert(nest("y", e => `[x = ${e}] = y`)([], [1]), 1);
assert(nest("y", e => `{ x = ${e} } = y`)([], { x: 2 }), 2);
assert(nest("y", e => `{ a: x = ${e} } = y`)([], { a: 3 }), 3);
assert(nest("y", e => `[x = function () { (${e}); }] = y`)([], [4]), 4);
assert(nest("y", e => `[x[(${e}, 0)]] = y`)([], [5])[0], 5);
assert(nest("y", e => `[x = (${e}), x = (z) => { [z = y] = z; }] = y`)([], [6, 7]), 7);
