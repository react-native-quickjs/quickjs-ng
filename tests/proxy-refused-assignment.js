/* An assignment that the defineProperty trap of a proxy refuses throws in
   strict code and is ignored in other code. */
import { assert, assertThrows } from "./assert.js";

const sloppy = Function("p", "k", "p[k] = 2; return 'ignored';");
const no = { defineProperty: () => false };
const targets = [() => ({}), () => ({ a: 1 }), () => [1], () => new Int8Array(1), () => new String("x")];

for (const target of targets) {
    for (const key of ["a", 5, Symbol.iterator, "length"]) {
        for (const wrap of [(p) => p, (p) => new Proxy(p, {}), (p) => Object.create(p)]) {
            const p = wrap(new Proxy(target(), no)), child = wrap.toString().includes("create");
            const own = Reflect.getOwnPropertyDescriptor(target(), key);
            if (own && !own.writable)
                continue;
            /* no trap is asked for an invalid index of a typed array */
            if (ArrayBuffer.isView(target()) && typeof key !== "symbol" && key !== "a")
                continue;
            if (child) {
                /* the property is made on the child, which takes it */
                assert(sloppy(p, key), "ignored");
                continue;
            }
            for (let i = 0; i < 3; i++)
                assertThrows(TypeError, () => { p[key] = 2; });
            assert(sloppy(p, key), "ignored");
            assert(Reflect.set(p, key, 2), false);
        }
    }
}
const q = new Proxy({ a: 1 }, no);
assertThrows(TypeError, () => { q.a = 2; });
assertThrows(TypeError, () => { q.b = 2; });
assertThrows(TypeError, () => { q.a++; });
assert(q.a, 1);
assert(Reflect.set({}, "a", 1, q), false);
const ok = new Proxy({ a: 1 }, { defineProperty: Reflect.defineProperty });
ok.a = 2;
ok.b = 3;
assert(ok.a + ok.b, 5);
