/* The descriptors that go through the getOwnPropertyDescriptor and
   defineProperty traps of a proxy. */
import { assert, assertThrows } from "./assert.js";

const forward = {
    getOwnPropertyDescriptor(...a) { return Reflect.getOwnPropertyDescriptor(...a); },
    defineProperty(...a) { return Reflect.defineProperty(...a); },
};
const show = (d) => d && Object.keys(d).map((k) => k + ":" + (typeof d[k] === "function" ? "fn" : d[k])).join();
const get = () => 1, set = (v) => {}, other = () => 2;

/* an accessor stays an accessor */
for (const configurable of [true, false]) {
    for (const d of [{ get }, { set }, { get, set }, { get: undefined }]) {
        const t = Object.defineProperty({}, "a", { ...d, configurable });
        const p = new Proxy(t, forward);
        const r = Object.getOwnPropertyDescriptor(p, "a");
        assert(show(r), show(Object.getOwnPropertyDescriptor(t, "a")));
        assert(r.get, d.get);
        assert(r.set, d.set);
    }
}
assert(show(Object.getOwnPropertyDescriptors(new Proxy({ get x() { return 1; } }, forward)).x),
       "get:fn,set:undefined,enumerable:true,configurable:true");

/* what a trap may not say about a fixed property */
const lie = (d, r) => Object.getOwnPropertyDescriptor(
    new Proxy(Object.defineProperty({}, "a", d), { getOwnPropertyDescriptor: () => r }), "a");
assert(lie({ value: 1 }, { value: 1 }).value, 1);
assert(lie({ value: NaN }, { value: NaN }).value, NaN);
assert(lie({ value: 1, writable: true }, { value: 2, writable: true }).value, 2);
assertThrows(TypeError, () => lie({ value: 1 }, { value: 2 }));
assertThrows(TypeError, () => lie({ value: 1 }, {}));
assertThrows(TypeError, () => lie({ get }, { get: other }));
assertThrows(TypeError, () => lie({ get }, { get, set }));
assertThrows(TypeError, () => lie({ get }, { value: 1 }));
assertThrows(TypeError, () => lie({ value: 1 }, { get }));
assertThrows(TypeError, () => lie({ value: 1, writable: true }, { value: 1 }));
assert(lie({ get }, { get }).get, get);

/* a fixed writable property */
const t = {};
assert(Reflect.defineProperty(new Proxy(t, forward), "a", { value: 1, writable: true }), true);
assert(show(Object.getOwnPropertyDescriptor(t, "a")), "value:1,writable:true,enumerable:false,configurable:false");
assert(Reflect.defineProperty(new Proxy(t, forward), "a", { value: 2 }), true);
assert(t.a, 2);
const yes = new Proxy(t, { defineProperty: () => true });
assert(Reflect.defineProperty(yes, "a", { value: 5 }), true);
assert(Reflect.defineProperty(yes, "a", { writable: true }), true);
assertThrows(TypeError, () => Reflect.defineProperty(yes, "a", { writable: false }));
assertThrows(TypeError, () => Reflect.defineProperty(yes, "a", { value: 2, writable: false }));
