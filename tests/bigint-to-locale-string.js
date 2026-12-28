import { assert, assertThrows } from "./assert.js";

const f = Object.getOwnPropertyDescriptor(BigInt.prototype, "toLocaleString");
assert(f.enumerable, false);
assert(f.value.length, 0);
assert(f.value.name, "toLocaleString");
assert(typeof 5n.toLocaleString(), "string");
assert(5n.toLocaleString("de-DE", {}), "5");
assertThrows(TypeError, () => f.value.call(5));
