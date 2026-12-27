import { assert, assertThrows } from "./assert.js";

// Atomics changes nothing in an immutable buffer, and says so before it looks at the other arguments
const buffer = new Int32Array([1, 2]).buffer.transferToImmutable(), a = new Int32Array(buffer);
const never = { valueOf() { throw new Error("asked for a value"); } };
for (const op of ["add", "and", "or", "sub", "xor", "exchange", "compareExchange", "store"])
    assertThrows(TypeError, () => Atomics[op](a, never, never, never));
assert(Atomics.load(a, 0), 1);
assert(Atomics.load(a, 1), 2);
