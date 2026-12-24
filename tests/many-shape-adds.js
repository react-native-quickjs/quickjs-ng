// One store adds a field to objects of many shapes: the shared table of additions serves it, and gives way when an object or a prototype changes what the store means.
import { assert } from "./assert.js";

function add(o, v) { "use strict"; o.added = v; return o; }
const make = [];
for (let i = 0; i < 40; i++) make.push(() => { const o = {}; for (let k = 0; k <= i % 20; k++) o["k" + i + "_" + k] = k; return o; });
function round(tag) {
    for (let i = 0; i < 40; i++) {
        const o = add(make[i](), tag + i);
        assert(o.added, tag + i);
        assert(Object.keys(o).length, i % 20 + 2);
        assert(Object.keys(o).at(-1), "added");
        assert(JSON.stringify(Object.getOwnPropertyDescriptor(o, "added")), JSON.stringify({ value: tag + i, writable: true, enumerable: true, configurable: true }));
        assert(o["k" + i + "_0"], 0);
    }
}
for (let r = 0; r < 30; r++) round("r" + r + "_");
// objects of the known shapes that take no new field
for (let i = 0; i < 40; i++) {
    for (const f of [Object.preventExtensions, Object.seal, Object.freeze]) {
        let name = "none";
        try { add(f(make[i]()), 1); } catch (e) { name = e.name; }
        assert(name, "TypeError");
    }
    const seen = [], p = new Proxy(make[i](), { set(t, k, v) { seen.push(k + v); return true; } });
    assert("added" in add(p, i), false);
    assert(seen.join(), "added" + i);
}
round("again");
// a setter, then a read-only property, on the prototype
let got = [];
Object.defineProperty(Object.prototype, "added", { set(v) { got.push(v); }, get() { return "proto"; }, configurable: true });
for (let i = 0; i < 40; i++) assert(Object.hasOwn(add(make[i](), i), "added"), false);
assert(got.length, 40);
delete Object.prototype.added;
round("deleted");
Object.defineProperty(Object.prototype, "added", { value: 5, writable: false, configurable: true });
for (let i = 0; i < 40; i++) { let name = "none"; try { add(make[i](), i); } catch (e) { name = e.name; } assert(name, "TypeError"); }
delete Object.prototype.added;
round("last");
