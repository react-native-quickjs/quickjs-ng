import { assert, assertThrows } from "./assert.js";

const source = { [Symbol.iterator]: null, length: 2, 0: "a", 1: "b" };
assert(Array.from(source).join(), "a,b");
assert(Array.from(source, (x) => x + x).join(), "aa,bb");
assert(Uint8Array.from({ [Symbol.iterator]: null, length: 1, 0: 7 })[0], 7);
assertThrows(TypeError, () => Array.from({ [Symbol.iterator]: 1, length: 1 }));
