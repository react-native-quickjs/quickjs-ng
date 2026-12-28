// Properties of arrays and typed arrays that a symbol names, in compiled code: found by the shape as those of other objects are, whatever happens to
// the elements, to the array and to its prototype.
import { assert } from "./assert.js";

const k = Symbol("k"), other = Symbol("other");
const count = (a, n) => { for (let i = 0; i < n; i++) { a[k]++; a[k]--; a[k] += 2; } return a[k]; };
const read = (a) => a[k];
const write = (a, v) => { a[k] = v; return a[k]; };
const make = (f) => { const a = f(); a[k] = 0; return a; };
const kinds = [() => [1, 2, 3], () => [], () => [1, , 3], () => new Array(100000), () => new Uint8Array(4), () => new Float64Array(2), () => ({ x: 1 }),
    () => new (class extends Array {})(), () => new (class extends Uint8Array {})(8), () => Array.from({ length: 50 }, (_, i) => i / 2)];

for (const f of kinds) {
    const a = make(f), n = a.length;
    assert(count(a, 2000), 4000);
    assert(a.length, n);
    assert(write(a, "text"), "text");
    assert(write(a, a), a);
    assert(write(a, 1.5), 1.5);
    assert(count(a, 200), 401.5);
    assert(Object.getOwnPropertySymbols(a)[0], k);
}
// one site for all of them
for (let r = 0; r < 300; r++)
    for (const f of kinds.slice(0, 6))
        assert(count(make(f), 3), 6);

// while the array grows, shrinks and gets holes
{
    const a = make(() => []);
    for (let i = 0; i < 3000; i++) {
        a.push(i);
        a[k] = a.length;
        assert(read(a), i + 1);
        if (i % 7 === 0) { a.pop(); a.length = a.length; }
        if (i % 7 === 0) a.push(i);
    }
    a.length = 0;
    assert(read(a), 3000);
}
// accessors, read-only properties and frozen arrays
{
    let gets = 0, sets = 0;
    const a = [1], b = make(() => [1]);
    Object.defineProperty(a, k, { get() { gets++; return 7; }, set(v) { sets += v; }, configurable: true });
    for (let i = 0; i < 1000; i++) { assert(write(a, 1), 7); assert(write(b, i), i); }
    assert(gets, 1000);
    assert(sets, 1000);
    for (const lock of [Object.freeze, (x) => Object.defineProperty(x, k, { writable: false })]) {
        const c = make(() => [1, 2]);
        assert(write(c, 5), 5);
        lock(c);
        let threw = 0;
        for (let i = 0; i < 100; i++) { try { write(c, 6); } catch (e) { threw += e instanceof TypeError; } }
        assert(threw, 100);
        assert(read(c), 5);
    }
}
// no property of its own: what the prototype has, a new one, and after it was deleted
{
    const a = make(() => [1]);
    for (let i = 0; i < 500; i++) read(a);
    assert(read([1]), undefined);
    Array.prototype[k] = "proto";
    assert(read([1]), "proto");
    assert(read(a), 0);
    delete a[k];
    assert(read(a), "proto");
    delete Array.prototype[k];
    assert(read(a), undefined);
    assert(write(a, 3), 3);
    a[other] = 1;
    assert(read(a), 3);
}
// a proxy and a string object answer in their own ways
{
    const seen = [], p = new Proxy([], { get(t, key) { seen.push(key); return 9; }, set(t, key, v) { seen.push(key, v); return true; } });
    assert(write(p, 4), 9);
    assert(seen.length, 3);
    assert(count(make(() => new String("ab")), 100), 200);
    const args = make(function () { return arguments; });
    assert(count(args, 100), 200);
}
