// Object.defineProperties and Object.create read every descriptor before they change the object.
import { assert, assertThrows } from "./assert.js";

for (const n of [1, 7, 8, 30]) {
    const o = {}, props = {};
    for (let i = 0; i < n; i++)
        props["p" + i] = { value: i, enumerable: true };
    props.bad = { get: 1 };
    assertThrows(TypeError, () => Object.defineProperties(o, props));
    assert(Object.getOwnPropertyNames(o).length, 0);
    props.bad = { get value() { return Object.getOwnPropertyNames(o).length; } };
    Object.defineProperties(o, props);
    assert(o.bad, 0);
    assert(Object.keys(o).length, n);
    assert(Object.create({}, props)["p" + (n - 1)], n - 1);
}
const fixed = Object.freeze({ a: 1 });
assertThrows(TypeError, () => Object.defineProperties(fixed, { a: { value: 1 }, b: { value: {} } }));
const later = Object.defineProperty({ a: { value: 1 } }, "b", { get() { throw new RangeError("b"); }, enumerable: true });
assertThrows(RangeError, () => Object.create({}, later));
