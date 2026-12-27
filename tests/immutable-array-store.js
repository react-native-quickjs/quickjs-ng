import { assert, assertThrows } from "./assert.js";

/* a store into a typed array over an immutable buffer is refused: an error in strict code */
for (const C of [Int8Array, Uint8Array, Uint8ClampedArray, Int16Array, Uint16Array, Int32Array, Uint32Array, Float16Array, Float32Array, Float64Array,
                 BigInt64Array, BigUint64Array]) {
    const big = C === BigInt64Array || C === BigUint64Array;
    const zero = big ? 0n : 0, one = big ? 1n : 1;
    const array = new C(new ArrayBuffer(16).transferToImmutable());
    assertThrows(TypeError, () => { array[0] = one; });
    const key = "0";
    assertThrows(TypeError, () => { array[key] = one; });
    assert(Reflect.set(array, 0, one), false);
    (0, eval)("(function (a, v) { a[0] = v; })")(array, one);
    assert(array[0], zero);
    /* what is behind the end is ignored, as in every typed array */
    const other = new C(1);
    other[1] = one;
    other[0] = one;
    assert(other[0], one);
}
