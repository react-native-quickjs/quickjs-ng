import { assert } from "./assert.js";

// The text of a native accessor whose key is not an identifier has the key as a computed one, as the syntax of a native function asks.
const text = (o, k, which = "get") => Object.getOwnPropertyDescriptor(o, k)[which].toString().replace(/\s+/g, " ");
for (const k of ["$&", "$`", "$'", "$+"]) {
    assert(text(RegExp, k), `function get ["${k}"]() { [native code] }`);
    assert(Object.getOwnPropertyDescriptor(RegExp, k).get.name, "get " + k);
}
for (const k of ["$1", "$_", "input", "lastMatch"])
    assert(text(RegExp, k), `function get ${k}() { [native code] }`);
assert(text(RegExp, "$_", "set"), "function set $_() { [native code] }");
assert(text(RegExp, Symbol.species), "function get [Symbol.species]() { [native code] }");
assert(text(Map.prototype, "size"), "function get size() { [native code] }");
assert(Object.getOwnPropertyDescriptor({ get "a b"() { return 1; } }, "a b").get.toString(), 'get "a b"() { return 1; }');
