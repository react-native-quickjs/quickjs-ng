import { assert, assertThrows } from "./assert.js";

const matches = (regexp) => [..." -059azAZ_"].filter((c) => regexp.test(c)).join("");
assert(matches(/[\s-0-9]/), " -09");
assert(matches(/[0-\s-9]/), " -09");
assert(matches(/[\d-a-z]/), "-059az");
assert(matches(/[\s-\d-z]/), " -059z");
assert(matches(/[\s-A-Z]/i), " -azAZ");
assert(matches(/[\s-]/), " -");
assert(matches(/[a-z\d]/), "059az");
assertThrows(SyntaxError, () => new RegExp("[\\s-0]", "u"));
assertThrows(SyntaxError, () => new RegExp("[0-\\s]", "u"));
