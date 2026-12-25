/* Object.freeze asks a proxy to make each data property read-only, also one
   that is said to be read-only, and leaves out a property without a descriptor. */
import { assert } from "./assert.js";

const log = [];
const t = { a: 1, b: 2, get c() { return 3; }, d: 4 };
const said = { a: { value: 1, writable: false, configurable: true, enumerable: true }, b: undefined };
Object.freeze(new Proxy(t, {
    preventExtensions: () => (Reflect.preventExtensions(t), true),
    getOwnPropertyDescriptor: (t, k) => k === "a" ? said.a : k === "d" ? (delete t.d, undefined) : Reflect.getOwnPropertyDescriptor(t, k),
    defineProperty: (t, k, d) => (log.push(k + JSON.stringify(d)), Reflect.defineProperty(t, k, d)),
}));
assert(log.join(" "), 'a{"writable":false,"configurable":false} b{"writable":false,"configurable":false} c{"configurable":false}');
assert(Object.getOwnPropertyDescriptor(t, "a").writable, false);
