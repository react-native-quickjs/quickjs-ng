// Array.from reads the iterator method once, and calls the one it has read.
import { assert, assertThrows } from "./assert.js";

for (const map of [undefined, x => x * 2]) {
    let reads = 0;
    const items = { get [Symbol.iterator]() { return reads++ ? undefined : function () { assert(this === items, true); return [1, 2][Symbol.iterator](); }; } };
    assert(Array.from(items, map).join(), map ? '2,4' : '1,2');
    assert(reads, 1);
}
assertThrows(TypeError, () => Array.from({ [Symbol.iterator]: () => 1 }));
class A extends Array { constructor() { super(); throw new RangeError; } }
assertThrows(RangeError, () => A.from([1]));
// the method is checked before the constructor is called
{
    let made = 0;
    assertThrows(TypeError, () => Array.from.call(function () { made++; }, { [Symbol.iterator]: 1 }));
    assert(made, 0);
}
