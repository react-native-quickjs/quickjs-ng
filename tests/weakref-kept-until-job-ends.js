/* The target of a WeakRef that was made or read in a job is there until that
   job ends, and can go away after it. */
import * as std from "qjs:std";
import { assert } from "./assert.js";

function churn(n) {
    let s = [];
    for (let i = 0; i < n; i++)
        s = [s.length, { i }];
    return s;
}

// made in this job
const made = [];
for (let i = 0; i < 50; i++)
    made.push(new WeakRef(i & 1 ? { i } : Symbol("s" + i)));
churn(100000);
std.gc();
for (const r of made)
    assert(r.deref() !== undefined);

let called = 0;
const registry = new FinalizationRegistry((held) => { assert(held, "held"); called++; });
(() => { const o = {}; registry.register(o, "held"); made.push(new WeakRef(o)); })();
std.gc();
assert(called, 0);

// a cycle that only the list holds
(() => { const a = {}, b = { a }; a.b = b; made.push(new WeakRef(a), new WeakRef(b)); })();

await null;
std.gc();
await null;
for (const r of made)
    assert(r.deref(), undefined);
assert(called, 1);

// read in this job: many times, the same object
let strong = { n: 1 };
const ref = new WeakRef(strong);
await null;
for (let i = 0; i < 100000; i++)
    assert(ref.deref().n, 1);
strong = null;
churn(1000);
std.gc();
assert(ref.deref().n, 1);
await null;
std.gc();
assert(ref.deref(), undefined);

// each job of a chain, and a callback that a builtin calls
strong = { n: 2 };
const second = new WeakRef(strong);
await Promise.resolve().then(() => {
    [0].forEach(() => { assert(second.deref().n, 2); strong = null; });
    std.gc();
    assert(second.deref().n, 2);
});
std.gc();
await null;
std.gc();
assert(second.deref(), undefined);
