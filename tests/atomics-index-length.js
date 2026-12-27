import { assertThrows } from "./assert.js";

// the length that an index is checked with is that of before the index was made a number
const never = { valueOf() { throw new Error("asked for a value"); } };
for (const op of ["add", "store", "notify", "compareExchange"]) {
    const buffer = new ArrayBuffer(4, { maxByteLength: 16 }), a = new Int32Array(buffer);
    assertThrows(RangeError, () => Atomics[op](a, { valueOf() { buffer.resize(16); return 2; } }, never, never));
}
