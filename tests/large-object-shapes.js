// Objects with many names, whose shapes caches hold only once they stopped growing: what is read stays right while they grow, lose names and change them.
function assert(a, b, what) { if (!Object.is(a, b)) throw new Error(`${what}: ${String(a)}, not ${String(b)}`); }

class Base { late() { return "base"; } get seen() { return this.n5; } }
const read = {
    n5: o => o.n5, late: o => o.late, absent: o => o.absent, call: o => o.late(), seen: o => o.seen, has: o => "absent" in o, key: (o, k) => o[k],
    put: (o, v) => { o.n6 = v; },
};
function make(n) { const o = new Base; for (let i = 0; i < n; i++) o["n" + i] = i; return o; }

for (const size of [100, 127, 128, 129, 130, 300, 2000]) {
    const o = make(size), twin = make(size);
    // so many reads that the caches take it, and then a change, over and over
    for (let round = 0; round < 6; round++) {
        for (let i = 0; i < size + 50; i++) {
            assert(read.n5(o), 5, "own");
            assert(read.seen(o), 5, "getter of the class");
            assert(read.key(o, "n" + i % size), i % size, "computed");
            read.put(o, i);
            assert(o.n6, i, "store");
            assert(read.late(o), Base.prototype.late, "inherited");
            assert(read.call(o), "base", "method");
            assert(read.absent(o), undefined, "absent");
            assert(read.has(o), false, "in");
            read.put(o, 6);
        }
        o["more" + round] = round;
        assert(read.key(o, "more" + round), round, "added");
    }
    // a new name hides what was inherited or absent
    o.late = () => "own";
    assert(read.call(o), "own", "hidden method");
    o.absent = 1;
    assert(read.absent(o), 1, "no longer absent");
    assert(read.has(o), true, "no longer absent, in");
    assert(read.call(twin), "base", "its twin");
    assert(read.absent(twin), undefined, "its twin");
    // deleted, changed to a getter, frozen
    delete o.n5;
    assert(read.n5(o), undefined, "deleted");
    assert(read.seen(o), undefined, "deleted, by the getter");
    Object.defineProperty(o, "n5", { get() { return "got"; }, configurable: true });
    assert(read.n5(o), "got", "getter");
    Object.freeze(o);
    let threw = false;
    try { (function () { "use strict"; o.n6 = 1; })(); } catch (e) { threw = e instanceof TypeError; }
    assert(threw, true, "frozen");
    assert(read.n5(twin), 5, "its twin at the end");
    assert(Object.keys(twin).length, size, "names of the twin");
}

// a prototype with many methods that grows while they are called
function Many() {}
const calls = [];
for (let i = 0; i < 400; i++) {
    Many.prototype["m" + i] = function () { return i; };
    if (i % 3 === 0) calls.push(new Function("o", `return o.m${i}();`));
    const o = new Many;
    for (let k = 0; k < calls.length; k++) assert(calls[k](o), k * 3, "method");
}
for (let r = 0; r < 200; r++) for (let k = 0; k < calls.length; k++) assert(calls[k](new Many), k * 3, "method, again");
Many.prototype.m3 = () => "new";
assert(calls[1](new Many), "new", "replaced method");
