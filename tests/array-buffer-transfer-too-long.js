import { assert, assertThrows } from "./assert.js";

const buffer = new ArrayBuffer(4, { maxByteLength: 8 });
assertThrows(RangeError, () => buffer.transfer(9));
assert(buffer.detached, false);
assert(buffer.transfer(8).byteLength, 8);
assert(buffer.detached, true);
