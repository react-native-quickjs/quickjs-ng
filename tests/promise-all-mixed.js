// Promise.all with elements of every kind side by side: ordinary promises, which it handles by themselves, and those whose own code must run.
import { assert } from "./assert.js";

const log = [];
const later = (v, n) => { let p = Promise.resolve(); for (let i = 0; i < n; i++) p = p.then(() => {}); return p.then(() => v); };
class Mine extends Promise {}
function mixed(k) {
    const own = Promise.resolve("own");
    own.then = function (a, b) { log.push("then"); return Promise.prototype.then.call(this, a, b); };
    const twice = { then(f) { f("first"); f("second"); } };
    return [k, Promise.resolve("p"), later("late", 5), twice, own, Mine.resolve("mine"), later("later", 9), undefined, new Promise((r) => r(later("in", 2)))];
}
const text = "p,late,first,own,mine,later,,in";

async function main() {
    for (let k = 0; k < 50; k++) {
        assert((await Promise.all(mixed(k))).join(), k + "," + text);
        assert((await Mine.all(mixed(k))).join(), k + "," + text);
        const s = await Promise.allSettled([...mixed(k), Promise.reject("no")]);
        assert(s.map((x) => (x.status === "rejected" ? "-" + x.reason : x.value)).join(), k + "," + text + ",-no");
    }
    assert(log.length, 150);

    // the places stay in order whatever the order of the outcomes, and the same promise can be there more than once
    const p = later("x", 3), all = await Promise.all(Array.from({ length: 40 }, (_, i) => (i % 3 === 0 ? p : later(i, 40 - i))));
    assert(all.every((v, i) => v === (i % 3 === 0 ? "x" : i)), true);
    assert(all.length, 40);

    // the first rejection counts, and the others are handled
    for (const n of [0, 1, 4]) {
        const list = Array.from({ length: 5 }, (_, i) => later(i, i));
        list[n] = later(0, 6).then(() => { throw new Error("first " + n); });
        list.push(later(0, 20).then(() => { throw new Error("later"); }));
        let e;
        try { await Promise.all(list); } catch (x) { e = x; }
        assert(e.message, "first " + n);
    }
    assert(await Promise.all([Promise.reject("r"), 1]).catch((x) => x), "r");

    // Promise.resolve belongs to the program when it was replaced, and is asked once
    {
        const resolve = Promise.resolve;
        let calls = 0, reads = 0;
        const list = [Promise.resolve(1), Promise.resolve(2)];
        Object.defineProperty(Promise, "resolve", { configurable: true, get() { reads++; return function (v) { calls++; return resolve.call(this, v); }; } });
        const q = Promise.all(list);
        Object.defineProperty(Promise, "resolve", { configurable: true, writable: true, enumerable: false, value: resolve });
        assert((await q).join(), "1,2");
        assert(calls, 2);
        assert(reads, 1);
    }
    // so does `then` of the prototype, in the middle of the list as well
    {
        const then = Promise.prototype.then;
        let calls = 0;
        function* list() {
            yield Promise.resolve(1);
            Promise.prototype.then = function (a, b) { calls++; assert(a.length, 1); assert(a.name, ""); a("mine"); a("again"); return then.call(this, a, b); };
            yield Promise.resolve(2);
            Promise.prototype.then = then;
            yield Promise.resolve(3);
        }
        const q = Promise.all(list());
        assert((await q).join(), "1,mine,3");
        assert(calls, 1);
    }
    // a list that throws closes nothing, one whose element cannot be taken is closed
    {
        let closed = 0;
        const own = Promise.resolve(1);
        Object.defineProperty(own, "constructor", { get() { throw new Error("ctor"); } });
        const list = { [Symbol.iterator]() { let i = 0; return { next: () => ({ done: false, value: i++ ? own : Promise.resolve(0) }), return() { closed++; return {}; } }; } };
        assert(await Promise.all(list).catch((x) => x.message), "ctor");
        assert(closed, 1);
    }
    assert((await Promise.all([])).length, 0);

    // the array is the program's own: elements that arrive do not ask setters of the prototype
    Object.defineProperty(Array.prototype, 1, { configurable: true, set() { throw new Error("setter"); } });
    const r = await Promise.all([later(1, 3), later(2, 1), later(3, 2)]);
    delete Array.prototype[1];
    assert(r.join(), "1,2,3");
}
let done = false;
main().then(() => { done = true; });
// a failure leaves the module with a rejected promise
await new Promise((r) => { const wait = (n) => (done || n === 0 ? r() : Promise.resolve().then(() => wait(n - 1))); wait(100000); });
assert(done, true);
