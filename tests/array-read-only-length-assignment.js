// An assignment to the read-only length of an array fails before the value is converted.
import { assert, assertThrows } from "./assert.js";

const calls = [];
const value = { valueOf() { calls.push("valueOf"); return 1; } };
const fixed = Object.defineProperty([1, 2], "length", { writable: false });

for (const a of [Object.freeze([1, 2]), fixed]) {
    // the test is a module, so this is strict code
    for (const v of [value, -1, 1.5, "x", 2, Symbol()]) {
        assertThrows(TypeError, () => { a.length = v; });
        assert(Reflect.set(a, "length", v), false);
        assert(a.length, 2);
    }
}
assert(calls.length, 0);

// a definition converts the value first
assertThrows(RangeError, () => Object.defineProperty(fixed, "length", { value: -1 }));
assertThrows(TypeError, () => Object.defineProperty(fixed, "length", { value: value }));
assert(calls.length > 0);

// a writable length still refuses an invalid value
assertThrows(RangeError, () => { [1].length = -1; });
const b = [1, 2, 3];
b.length = 1;
assert(b.length, 1);
