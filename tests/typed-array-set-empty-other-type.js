/* A typed array of BigInts and one of numbers do not mix, also when the
   source has no element. */
import { assert } from "./assert.js";

const name = (f) => { try { f(); } catch (e) { return e.name; } return "none"; };
for (const Big of [BigInt64Array, BigUint64Array]) {
    for (const Num of [Int8Array, Uint8ClampedArray, Uint32Array, Float64Array]) {
        for (const n of [0, 1]) {
            assert(name(() => new Num(3).set(new Big(n))), "TypeError");
            assert(name(() => new Big(3).set(new Num(n), 1)), "TypeError");
            assert(name(() => new Num(new Big(n))), "TypeError");
        }
        assert(name(() => new Num(1).set(new Big(3))), "RangeError");
        assert(name(() => new Num(3).set(new Num(0), 3)), "none");
    }
    assert(name(() => new Big(2).set(new BigInt64Array(0))), "none");
    assert(name(() => new Big(2).set([])), "none");
}
