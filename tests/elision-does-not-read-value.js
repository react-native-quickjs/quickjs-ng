// An elision of an array pattern steps the iterator and does not read `value` from the result.
import { assert } from "./assert.js";

let reads = 0, steps = 0, closed = 0;
const it = {
    [Symbol.iterator]() {
        return {
            next() { return { get done() { return ++steps > 5; }, get value() { return ++reads; } }; },
            return() { closed++; return {}; },
        };
    },
};
function counts(f) { reads = steps = closed = 0; f(); return [reads, steps, closed].join(); }

assert(counts(() => { const [, a] = it; assert(a, 1); }), "1,2,1");
assert(counts(() => { let a, b; [, a, , b] = it; assert(a + b, 3); }), "2,4,1");
assert(counts(() => { (function ([, , a]) { assert(a, 1); })(it); }), "1,3,1");
assert(counts(() => { const [, ...r] = it; assert(r.length, 4); }), "4,6,0");
assert(counts(() => { const [, , , , , , a] = it; assert(a, undefined); }), "0,6,0");
assert(counts(() => { for (const [, a] of [it, it]) assert(a > 0); }), "2,4,2");
assert(counts(() => { function* g() { yield* it; } const [, a] = g(); assert(a, 1); }), "1,4,1");

function second([, b]) { return b; }
for (let i = 0; i < 300; i++) {
    assert(second([i, i + 1]), i + 1);
    assert(second("*default*".slice(i % 9)), "*default*".slice(i % 9)[1]);
    assert(second(new Set([i, -i - 1])), -i - 1);
    assert(counts(() => assert(second(it), 1)), "1,2,1");
}

let message = "";
try { const [, a] = { [Symbol.iterator]() { return { next() { throw new Error("next"); }, return() { closed = -1; } }; } }; } catch (e) { message = e.message; }
assert(message + closed, "next1");
for (const name of ["*default*", "x"]) { const [a, , b] = [name, name, name]; assert(a + b, name + name); }
