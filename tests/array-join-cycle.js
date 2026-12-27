// An array that contains itself gives nothing at that place of its text.
import { assert, assertThrows } from "./assert.js";

const a = [1, , 3];
a[1] = a;
assert(String(a), "1,,3");
assert(a.join("-"), "1--3");
assert(a.toLocaleString(), "1,,3");
const b = [a, a, 4];
assert(String(b), "1,,3,1,,3,4");
a[1] = b;
assert(String(a), "1,,,4,3");
assert(String(b), "1,,3,1,,3,4");
const like = { length: 2, 0: 5, toString: Array.prototype.join };
like[1] = like;
assert(String(like), "5,");
// an error on the way leaves nothing behind
const c = [6, { toString() { throw new RangeError("x"); } }];
assertThrows(RangeError, () => String(c));
c[1] = 7;
c[2] = [c];
assert(String(c), "6,7,");
