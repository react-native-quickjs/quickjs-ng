// Captured consts are constants of compiled code once they have a value. What is no const, has no value yet, or is another module's stays a variable.
import { assert } from "./assert.js";
import { count, step, total, ten, list, again, viaDefault, fn, setFn } from "./fixture_const_variables.js";
import def, * as ns from "./fixture_const_variables.js";

const thrown = (f) => { try { f(); } catch (e) { return e; } };

// every kind of value
{
    const i = 7, d = 0.5, neg = -0, nan = NaN, yes = true, no = false, u = undefined, nul = null, s = "ab", big = 10n, sym = Symbol("s"), o = { a: 1, [sym]: 2 }, a = [1, 2, 3],
        ta = new Uint32Array(4), f = (x) => x + i, re = /b/, long = "x".repeat(300) + s;
    const all = (n) => {
        let r = 0;
        for (let k = 0; k < n; k++) {
            r += i + d + (Object.is(neg, -0) ? 1 : 0) + (nan !== nan ? 1 : 0) + (yes ? 1 : 0) + (no ? 100 : 0) + (u === undefined ? 1 : 0) + (nul === null ? 1 : 0);
            r += s.length + Number(big) + o.a + o[sym] + a[k % 3] + f(1) + (re.test(s) ? 1 : 0) + long.length;
            ta[k & 3] = k;
        }
        return r;
    };
    const one = all(3) / 3;
    for (let r = 0; r < 40; r++) assert(all(300), one * 300);
    assert(ta.join(), "296,297,298,299");
    // the object stays the same, not what is in it
    o.a = 5; a.push(100); a[0] = 11;
    assert(all(300), one * 300 + 4 * 300 + 10 * 100);
    delete o.a;
    assert(Number.isNaN(all(1)), true);
}

// a let is a variable, also beside a const
{
    let v = 1;
    const c = 2, set = (x) => { v = x; }, sum = (n) => { let r = 0; for (let k = 0; k < n; k++) r += v * c; return r; };
    for (let r = 0; r < 40; r++) assert(sum(300), 600);
    set(3); assert(sum(300), 1800);
    set("4"); assert(sum(300), 2400);
}

// compiled before the const has its value
{
    const early = (n, use) => { let r = 0; for (let k = 0; k < n; k++) r += use ? late : 1; return r; };
    for (let r = 0; r < 40; r++) assert(early(300, false), 300);
    assert(thrown(() => early(1, true)) instanceof ReferenceError, true);
    assert(typeof thrown(() => typeof late), "object");
    const late = 3;
    for (let r = 0; r < 40; r++) assert(early(300, true), 900);
}

// one variable for each turn of a loop, and for each call
{
    const fs = [];
    for (const x of [1, 2, 3]) fs.push((n) => { let r = 0; for (let k = 0; k < n; k++) r += x; return r; });
    for (let j = 0; j < 40; j++) for (let q = 0; q < 3; q++) assert(fs[q](200), 200 * (q + 1));
    const make = (y) => { const z = y * 2; return (n) => { let r = 0; for (let k = 0; k < n; k++) r += z; return r; }; };
    const m1 = make(1); for (let j = 0; j < 40; j++) assert(m1(200), 400);
    const m2 = make(2); for (let j = 0; j < 40; j++) { assert(m2(200), 800); assert(m1(200), 400); }
}

// writes to a const throw, and the name of a function in its own body
{
    const c = 1, w = (n) => { for (let k = 0; k < n; k++) if (k === 299) c = 2; };
    for (let r = 0; r < 40; r++) { assert(thrown(() => w(300)) instanceof TypeError, true); assert(c, 1); }
    const self = (function me(n) { "use strict"; return n === 0 ? 0 : 1 + me(n - 1); });
    for (let r = 0; r < 100; r++) assert(self(30), 30);
    class K { static make(n) { let r = 0; for (let k = 0; k < n; k++) r += new K().v; return r; } v = 2; }
    for (let r = 0; r < 40; r++) assert(K.make(100), 200);
}

// imported: the other module writes `count`, `fn` and, by way of a second name, `again`; `ten` and `list` are its consts
{
    const read = (n) => { let r = 0; for (let k = 0; k < n; k++) r += count + ten; return r; };
    const calls = (n) => { let r = 0; for (let k = 0; k < n; k++) r += fn(k & 1); return r; };
    const more = (n) => { let r = 0; for (let k = 0; k < n; k++) r += again + viaDefault + ns.count + def; return r; };
    for (let t = 0; t < 5; t++) {
        for (let r = 0; r < 40; r++) {
            assert(read(300), (t + 10) * 300);
            assert(total(300), (t + 10) * 300);
            assert(calls(300), 300 * t + 150);
            assert(more(100), (3 * t + 1) * 100);
        }
        step();
        setFn((x) => x + t + 1);
    }
    const inner = (n) => { let r = 0; for (let k = 0; k < n; k++) { r += count; if (k === 149) step(); } return r; };
    for (let r = 0; r < 40; r++) { const c = count; assert(inner(300), c * 150 + (c + 1) * 150); }
    assert(list.length, 3);
}
