/* A spread reads Symbol.iterator of its source once. */
import { assert, assertThrows } from "./assert.js";

let reads = 0;
const source = (n) => ({ get [Symbol.iterator]() { reads++; return function* () { for (let i = 0; i < n; i++) yield i; }; } });
const own = (a) => Object.defineProperty(a, Symbol.iterator, { get() { reads++; return Array.prototype.values; } });
const once = (f, want) => { reads = 0; const r = f(); assert(String(r), want); assert(reads, 1); };
for (let i = 0; i < 4; i++) {
    once(() => [...source(3)], "0,1,2");
    once(() => [7, ...source(2), 8], "7,0,1,8");
    once(() => Math.max(...source(5)), "4");
    once(() => new Array(...source(2)), "0,1");
    once(() => [...own([1, 2])], "1,2");
    once(() => [...own([1, , 2])], "1,,2");
    once(() => [...own(["a", , {}])].length, "3");
    once(() => [...new Proxy([1, 2], { get(t, k) { if (k === Symbol.iterator) reads++; return Reflect.get(t, k); } })], "1,2");
}
for (const bad of [null, undefined, 1, {}, { [Symbol.iterator]: 1 }, { [Symbol.iterator]: null }, { [Symbol.iterator]: () => 1 }])
    assertThrows(TypeError, () => [...bad]);
