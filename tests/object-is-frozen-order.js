/* Object.isFrozen and Object.isSealed ask for the extensibility first and
   read no key of an object that is extensible. */
import { assert } from "./assert.js";

let log;
const h = {};
for (const n of ["isExtensible", "ownKeys", "getOwnPropertyDescriptor"])
    h[n] = (...a) => { log.push(n); return Reflect[n](...a); };
for (const f of [Object.isFrozen, Object.isSealed]) {
    log = [];
    assert(f(new Proxy({ a: 1 }, h)), false);
    assert(log.join(), "isExtensible");
    log = [];
    assert(f(new Proxy(Object.freeze({ a: 1 }), h)), true);
    assert(log.join(), "isExtensible,ownKeys,getOwnPropertyDescriptor");
    assert(f(Object.preventExtensions({})), true);
    assert(f(Object.preventExtensions({ a: 1 })), false);
    assert(f({}), false);
}
assert(Object.isFrozen(Object.seal({ a: 1 })), false);
assert(Object.isSealed(Object.seal({ a: 1 })), true);
