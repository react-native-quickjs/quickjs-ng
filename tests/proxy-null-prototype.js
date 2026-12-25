/* The prototype traps of a proxy over an object that is not extensible and
   has no prototype. */
import { assert, assertThrows } from "./assert.js";

const t = Object.preventExtensions(Object.create(null));
const nulls = [() => null, () => JSON.parse("null"), () => Object.getPrototypeOf(Object.prototype),
               () => [null, 1.5][0], () => new Array(3).fill(null)[2], () => Reflect.getPrototypeOf(t)];
for (let round = 0; round < 50; round++) {
    for (const f of nulls) {
        const p = new Proxy(t, { getPrototypeOf: () => { const x = [round + 0.5, "a" + round, {}]; return x && f(); },
                                 setPrototypeOf: () => true });
        assert(Object.getPrototypeOf(p), null);
        assert(p instanceof Array, false);
        assert(Reflect.setPrototypeOf(p, f()), true);
        assertThrows(TypeError, () => Reflect.setPrototypeOf(p, Array.prototype));
    }
}
assertThrows(TypeError, () => Object.getPrototypeOf(new Proxy(t, { getPrototypeOf: () => Array.prototype })));
