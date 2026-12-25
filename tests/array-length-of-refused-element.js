/* An element that a sealed or frozen array refuses does not change its
   length. */
import { assert } from "./assert.js";

const makes = [() => [1.5, 2, "x"], () => [, , 1], () => [], () => { const a = [1, 2]; a.named = 1; return a; }, () => new Array(4)];
const stops = [Object.seal, Object.freeze, Object.preventExtensions];
const descs = [{ value: 1 }, { get() { return 1; }, configurable: true }, { value: 1, writable: true, enumerable: true, configurable: true }];

for (const make of makes) for (const stop of stops) for (const desc of descs) {
    const a = stop(make()), length = a.length;
    for (const index of [length, length + 1, length + 5, 4294967294]) {
        assert(Reflect.defineProperty(a, index, desc), false);
        let name = "";
        try { Object.defineProperty(a, index, desc); } catch (e) { name = e.name; }
        assert(name, "TypeError");
        assert(Reflect.set(a, index, 1), false);
        assert(a.length, length);
        assert(index in a, false);
    }
}
