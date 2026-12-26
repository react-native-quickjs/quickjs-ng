// String.prototype is a string: its length can be neither changed nor deleted.
import { assert, assertThrows } from "./assert.js";

const d = Object.getOwnPropertyDescriptor(String.prototype, "length");
assert([d.value, d.writable, d.enumerable, d.configurable].join(), "0,false,false,false");
assertThrows(TypeError, () => { delete String.prototype.length; });
assert(Reflect.deleteProperty(String.prototype, "length"), false);
assert(String.prototype.length, 0);
