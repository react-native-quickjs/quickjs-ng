/* Every kind of value as a condition. */
import { assert } from "./assert.js";
function val(x) { return x ? 1 : 0 } function not(x) { return !x } function pick(x) { return x ? x : 7 }
function two(x, y) { let n = 0; if (x) n++; if (!y) n += 2; while (x && n < 5) n++; return n }
const all = [0, -0, 1, -1, 0.5, -0.5, NaN, Infinity, -Infinity, 5e-324, -5e-324, 2.2e-308, 1.1e-310, 1e308, 2 ** 31, -(2 ** 31), '', 'a', 'a'.repeat(20) + 'b', null, undefined, true, false, {}, [], 0n, 1n, 1n << 80n, Symbol(), val];
const want = [0, 0, 1, 1, 1, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1, 1, 0, 0, 1, 0, 1, 1, 0, 1, 1, 1, 1];
let bad = 0;
for (let r = 0; r < 4000; r++) for (let i = 0; i < all.length; i++) {
  const x = all[i], w = want[i];
  if (val(x) !== w || not(x) !== !w || (w ? !Object.is(pick(x), x) : pick(x) !== 7) || two(x, x) !== (w ? 5 : 2)) bad++;
}
assert(bad, 0);
