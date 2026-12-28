// What the parameters of a generator captured, in an initializer or as its mapped `arguments`, keeps the generator's variables while nothing else does.
import * as std from "qjs:std";
import { assert } from "./assert.js";

const make = (0, eval)(`({
    *args(a, keep) { keep.it = arguments; yield a; yield a; },
    *closure(a, keep, f = () => a) { keep.it = f; yield a; yield a; },
    async *asyncArgs(a, keep) { keep.it = arguments; yield a; yield a; },
    async *asyncClosure(a, keep, f = () => a) { keep.it = f; yield a; yield a; },
})`);
const read = { args: k => k[0], closure: k => k(), asyncArgs: k => k[0], asyncClosure: k => k() };

// The generator and its argument refer to each other, and only what was captured is given back.
function start(name, id, weak) {
    const keep = {}, v = { id, it: null };
    v.it = make[name](v, keep);
    v.it.next();
    weak?.push(new WeakRef(v), new WeakRef(v.it));
    return keep.it;
}
function junk() { const a = []; for (let i = 0; i < 100; i++) a.push({ id: -1, a }); return a.length; }

for (const name of Object.keys(make)) {
    const kept = [];
    for (let i = 0; i < 20; i++)
        kept.push(start(name, i));
    std.gc();
    junk();
    for (let i = 0; i < 20; i++)
        assert(read[name](kept[i]).id, i, name);

    // when that goes, all of it does
    const weak = [];
    (function () { for (let i = 0; i < 20; i++) start(name, i, weak); })();
    junk();
    await null;
    std.gc();
    assert(weak.filter(w => w.deref() !== undefined).length <= 2, true, name);      // a register may still name the last one
}

// The arguments object and the parameter stay one variable until the generator ends.
const keep = {}, it = make.args(1, keep);
assert(it.next().value, 1);
std.gc();
keep.it[0] = 2;
assert(it.next().value, 2);
assert(it.next().done, true);
keep.it[0] = 3;
assert(keep.it[0], 3);
