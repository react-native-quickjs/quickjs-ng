/* lastIndexOf finds a negative number in each signed typed array. */
import { assert } from "./assert.js";

for (const C of [Int8Array, Int16Array, Int32Array, Float32Array, Float64Array]) {
    for (const v of [-1, -128, -2, 127, 0]) {
        const a = new C([9, v, 9, v, 9]);
        assert(a.indexOf(v), 1);
        assert(a.lastIndexOf(v), 3);
        assert(a.lastIndexOf(v, 2), 1);
        assert(a.lastIndexOf(v, 0), -1);
        assert(a.includes(v), true);
    }
    assert(new C([255, 1]).lastIndexOf(255), C === Int8Array ? -1 : 0);
}
assert(new BigInt64Array([9n, -1n, 9n]).lastIndexOf(-1n), 1);
assert(new Uint8Array([255, 1]).lastIndexOf(-1), -1);
