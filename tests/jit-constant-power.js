// a ** b of two constants: a whole number that a double holds exactly is computed when the code is made; the value is that of the operator.
import { assert } from "./assert.js";

const same = (f, x) => { for (let i = 0; i < 3000; i++) { const v = f(); if (!Object.is(v, x)) assert(v, x); } };
const p = Math.pow, n = (x) => x;
same(() => 2 ** 53, 9007199254740992);
same(() => 2 ** 54, 18014398509481984);
same(() => 2 ** 31, 2147483648);
same(() => 2 ** 30, 1073741824);
same(() => (-2) ** 31, -2147483648);
same(() => (-2) ** 53, -9007199254740992);
same(() => (-1) ** 3, -1);
same(() => 0 ** 0, 1);
same(() => (-0) ** 3, -0);
same(() => (-0) ** 2, 0);
same(() => NaN ** 0, 1);
same(() => 3 ** 33, 5559060566555523);
same(() => 3 ** 34, p(n(3), n(34)));
same(() => 10 ** 15, 1000000000000000);
same(() => 10 ** 16, 10000000000000000);
same(() => 2 ** -1, 0.5);
same(() => 2 ** 0.5, Math.SQRT2);
same(() => 0.5 ** 2, 0.25);
same(() => 1 ** Infinity, NaN);
same(() => (2 ** 53) | 0, 0);
same(() => (2 ** 32) >>> 0, 0);
same(() => [1, 2, 3][2 ** 1], 3);
