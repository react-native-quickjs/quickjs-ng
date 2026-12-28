// One wrapper around many functions: which one a call leads to is taken from the closure that is called, not from what all of them led to together.
import { assert } from "./assert.js";

const apply = Reflect.apply;
function wrap(fn) {
    function wrapped(...args) { try { return apply(fn, this, args); } catch (e) { e.seen = (e.seen ?? 0) + 1; throw e; } }
    wrapped.inner = fn;
    return wrapped;
}
function plain(fn) { return function (a, b) { return fn(a, b); }; }
function changing(fn) { return { call(a, b) { return fn.call(this, a, b); }, set(f) { fn = f; } }; }

const add = (a, b) => a + b, sub = (a, b) => a - b, mul = (a, b) => a * b, max = (a, b) => (a > b ? a : b), or = (a, b) => a | b, self = function () { return this; };
const fns = [add, sub, mul, max, or, Math.min];
for (const make of [wrap, plain]) {
    const all = fns.map(make);
    // every one of them has been called from the one place in the wrapper
    for (let i = 0; i < 3000; i++)
        assert(all[i % 6](i, 7), fns[i % 6](i, 7));
    // a loop for each: it knows the closure
    const one = all[0], two = all[1], six = all[5];
    const loops = [(n) => { let s = 0; for (let i = 0; i < n; i++) s += one(i, 1); return s; }, (n) => { let s = 0; for (let i = 0; i < n; i++) s += two(i, 1); return s; },
        (n) => { let s = 0; for (let i = 0; i < n; i++) s += six(i, 5); return s; }];
    for (let r = 0; r < 20; r++) {
        assert(loops[0](1000), 500500);
        assert(loops[1](1000), 498500);
        assert(loops[2](1000), 4985);
    }
}

// the variable changes after code was made for what it held
{
    const list = fns.slice(0, 5).map(changing);
    for (let i = 0; i < 2000; i++)
        assert(list[i % 5].call(i, 3), fns[i % 5](i, 3));
    const c = list[0], loop = (n) => { let s = 0; for (let i = 0; i < n; i++) s += c.call(i, 2); return s; };
    for (let r = 0; r < 20; r++) assert(loop(1000), 501500);
    c.set(sub);
    for (let r = 0; r < 20; r++) assert(loop(1000), 497500);
    c.set(() => "x");
    assert(loop(2), "0xx");
    c.set(3);
    let e; try { loop(1); } catch (x) { e = x; }
    assert(e instanceof TypeError, true);
}

// `this`, the number of arguments, and errors go through
{
    const who = wrap(self), count = wrap(function () { return arguments.length; }), fail = wrap((x) => { if (x > 990) throw new RangeError("at " + x); return x; });
    const o = { who, count };
    const loop = (n) => { let s = 0; for (let i = 0; i < n; i++) { if (o.who() !== o) throw new Error("this"); s += o.count(1, 2, i) + o.count(); } return s; };
    for (let r = 0; r < 20; r++) assert(loop(500), 1500);
    const until = (n) => { for (let i = 0; ; i++) fail(i, n); };
    for (let r = 0; r < 30; r++) {
        let e; try { until(0); } catch (x) { e = x; }
        assert(e.message, "at 991");
        assert(e.seen, 1);
    }
}

// a wrapper of a wrapper, and one that holds itself
{
    const deep = wrap(wrap(wrap(add))), loop = (n) => { let s = 0; for (let i = 0; i < n; i++) s += deep(i, 1); return s; };
    for (let r = 0; r < 20; r++) assert(loop(1000), 500500);
    const ring = (fn) => { const f = (n) => (n === 0 ? 0 : 1 + f(n - 1) + (fn ? 0 : 1)); return f; }, a = ring(true), b = ring(false);
    for (let r = 0; r < 300; r++) { assert(a(20), 20); assert(b(20), 40); }
}
