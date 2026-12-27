// A set such as \d at either end of a range stands for itself, the dash and the other end; what follows does not begin with that end.
import { assert, assertThrows } from "./assert.js";

const all = (re) => { let s = ""; for (let i = 32; i < 127; i++) if (re.test(String.fromCharCode(i))) s += String.fromCharCode(i); return s; };

assert(all(/[\d-a-z]/), "-0123456789az");
assert(all(/[a-\d-z]/), "-0123456789az");
assert(all(/[a-\d-b-e]/), "-0123456789abcde");
assert(all(/[\d-\d-c]/), "-0123456789c");
assert(all(/[\d-A-C]/i), "-0123456789ACac");
assert(all(/[^\d-!-~]/), " \"#$%&'()*+,./:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_`abcdefghijklmnopqrstuvwxyz{|}");
assert(all(/[\d-]/), "-0123456789");
assert(all(/[\d-a]/), "-0123456789a");
for (const s of ["[\\d-a-z]", "[a-\\d]"])
    assertThrows(SyntaxError, () => new RegExp(s, "u"));
