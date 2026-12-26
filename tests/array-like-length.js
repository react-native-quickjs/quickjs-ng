// The length of an array-like is ToLength of its property: 0 when it is negative, and it does not wrap at 2^32.
import { assert } from "./assert.js";
for (const length of [-1, -5.5, -Infinity, NaN, "x", null, undefined, -(2 ** 32) + 3]) {
    const o = { length, 0: "a", 1: "b" }, name = String(length);
    assert(((...a) => a.length).apply(null, o), 0, "apply " + name);
    assert(Reflect.apply((...a) => a.length, null, o), 0, "Reflect.apply " + name);
    assert(Reflect.construct(Array, o).length, 0, "Reflect.construct " + name);
    assert([].values.call(o).next().done, true, "iterator " + name);
    assert([...{ __proto__: o, [Symbol.iterator]: [].values }].length, 0, "spread " + name);
    let n = 0;
    for (const x of { __proto__: o, [Symbol.iterator]: [].values }) if (++n > 9) break;
    assert(n, 0, "for-of " + name);
    const r = /b/;
    r.exec = () => Object.assign(Object.create(o), { index: -5 });
    assert("abab".replace(r, "-"), "-bab", "replace " + name);
}
let threw = false;
try { Math.max.apply(null, { length: 2 ** 32 + 1 }); } catch { threw = true; }
assert(threw);
assert([].values.call({ length: 2 ** 32 + 1, 0: "a", 1: "b" }).next().value, "a");
assert(((...a) => a.join()).apply(null, { length: 2, 0: "a", 1: "b" }), "a,b");
