// The new length of a buffer and its greatest one are indices: what is not finite, or does not fit, is refused and does not become 0 or wrap.
import { assert, assertThrows } from "./assert.js";
for (const v of [Infinity, -Infinity, -1, 2 ** 64, 2 ** 64 + 4096, 2 ** 53]) {
    const b = new ArrayBuffer(4, { maxByteLength: 8 }), a = new Uint8Array(b).fill(5);
    assertThrows(RangeError, () => b.resize(v));
    assert(b.byteLength, 4);
    assert(a.join(), "5,5,5,5");
    assertThrows(RangeError, () => new ArrayBuffer(0, { maxByteLength: v }));
}
for (const [v, n] of [[NaN, 0], [-0.9, 0], ["3", 3], [7.9, 7], [undefined, 0], [null, 0]]) {
    const b = new ArrayBuffer(4, { maxByteLength: 8 });
    b.resize(v);
    assert(b.byteLength, n);
}
