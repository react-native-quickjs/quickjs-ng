// splice on an array whose length is read-only throws before it adds an element.
import { assert, assertThrows } from "./assert.js";

for (const [of, args] of [[[], [0, 0, 3]], [[1, 2], [0, 0, 3]], [[1.5, 2.5], [1, 0, 3.5]], [['a', 'b'], [2, 0, 'c']], [['a', 'b'], [0, 0, 'c', 'd']]]) {
    const a = Object.defineProperty([...of], 'length', { writable: false });
    assertThrows(TypeError, () => a.splice(...args));
    assert(a.length, of.length);
    assert(of.length in a, false);
    assert(Object.keys(a).length, of.length);
}
// as many as were taken out: they are stored, and then the length is set all the same
const same = Object.defineProperty([1, 2, 3], 'length', { writable: false });
assertThrows(TypeError, () => same.splice(1, 1, 5));
assert(same.join(), '1,5,3');
