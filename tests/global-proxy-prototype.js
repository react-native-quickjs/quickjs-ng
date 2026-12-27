import { assert, assertThrows } from "./assert.js";

const read = new Function("return missingName");
const log = [];
Object.setPrototypeOf(Object.prototype === Object.getPrototypeOf(globalThis) ? globalThis : Object.getPrototypeOf(globalThis), new Proxy({ present: 5 }, {
    has(target, key) { log.push(key); return key in target; },
}));
for (let i = 0; i < 3; i++) {
    assertThrows(ReferenceError, read);
    assert(typeof missingName, "undefined");
    assert(new Function("return present")(), 5);
}
assert(log.includes("missingName"));
assertThrows(ReferenceError, () => (0, eval)("missingName"));
