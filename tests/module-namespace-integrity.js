// Object.seal, Object.freeze and Object.assign on a module's namespace, while an export has no value yet and after.
import { assert, assertThrows } from "./assert.js";
import * as ns from "./module-namespace-integrity.js";

a = 1;
const copy = {};
assertThrows(ReferenceError, () => Object.assign(copy, ns));
assert(JSON.stringify(copy), '{"a":1}');
assertThrows(ReferenceError, () => ({ ...ns }));
assertThrows(TypeError, () => Object.freeze(ns)); // `a` comes first, and stays writable
assertThrows(ReferenceError, () => Object.seal(ns));
export var a;
export let b = 2;
assert(Object.seal(ns), ns);
assert(Object.isSealed(ns), true);
assertThrows(TypeError, () => Object.freeze(ns));
assert(JSON.stringify({ ...ns }), '{"a":1,"b":2}');
assert(Reflect.defineProperty(ns, 'a', { writable: false }), false);
a = 3;
assert(ns.a, 3);
