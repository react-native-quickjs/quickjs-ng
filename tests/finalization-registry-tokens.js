/* A FinalizationRegistry keeps neither its targets nor its unregister tokens, and finds the entries of a token without a look at all the others. */
import * as std from "qjs:std";
import { assert } from "./assert.js";

const alive = (refs) => refs.filter((r) => r.deref() !== undefined).length;
const step = () => new Promise((ok) => ok()).then(() => {});
const seen = [];
const registry = new FinalizationRegistry((held) => { seen.push(held); });
const own = [], targets = [], tokens = [], shared = [], cycles = [], symbols = [];

(function () {
    const token = {};

    shared.push(new WeakRef(token));
    for (let i = 0; i < 100; i++) {
        const a = { i }, b = { i }, t = { i }, c = { i }, d = { i };

        registry.register(a, "own", a);
        registry.register(b, "other", t);
        registry.register(c, "shared", token);
        d.self = d;
        d.token = { d };
        registry.register(d, "cycle", d.token);
        own.push(new WeakRef(a));
        targets.push(new WeakRef(b));
        tokens.push(new WeakRef(t));
        cycles.push(new WeakRef(d));

        const s = Symbol(i);
        registry.register(s, "symbol", s);
        symbols.push(new WeakRef(s));
    }
})();
await step();
std.gc();
assert(alive(own), 0, "targets that are their own token");
assert(alive(targets), 0, "targets with another token");
assert(alive(tokens), 0, "tokens");
assert(alive(shared), 0, "one token of many");
assert(alive(cycles), 0, "targets that name their token");
assert(alive(symbols), 0, "symbols that are their own token");
await step();
assert(seen.length, 500, "calls");

// a token that is gone takes nothing with it: the entry is there until its target goes
seen.length = 0;
let kept = { kept: 1 };
(function () { registry.register(kept, "kept", {}); })();
await step();
std.gc();
await step();
assert(seen.length, 0);
kept = null;
await step();
std.gc();
await step();
assert(seen.join(), "kept");

// unregister: every entry of the token, no other, and only once
seen.length = 0;
(function () {
    const token = {}, symbol = Symbol("token"), hold = [];

    for (let i = 0; i < 50; i++) {
        const o = {}, p = {}, q = {};

        hold.push(o, p, q);
        registry.register(o, "o", token);
        registry.register(p, "p", symbol);
        registry.register(q, "q", q);
    }
    assert(registry.unregister({}), false);
    assert(registry.unregister(token), true);
    assert(registry.unregister(token), false);
    assert(registry.unregister(symbol), true);
    assert(registry.unregister(symbol), false);
    for (let i = 2; i < hold.length; i += 6)
        assert(registry.unregister(hold[i]), true);
})();
await step();
std.gc();
await step();
assert(seen.join(""), "q".repeat(25));

// what one entry holds is all that keeps the target of the next, and the one after that
seen.length = 0;
(function () {
    const token = {};
    let held = null;

    for (let i = 0; i < 20; i++) {
        const o = { i };

        registry.register(o, held, token);
        held = { o };
    }
    registry.register(token, held, token);
    held = null;
    assert(registry.unregister(token), true);
})();
await step();
std.gc();
await step();
assert(seen.length, 0);

// a map's value is a WeakRef to its own key, or holds a registry the key is registered in
(function () {
    const map = new WeakMap(), more = new WeakMap();

    for (let i = 0; i < 100; i++) {
        const o = { i }, r = new FinalizationRegistry(() => {});

        r.register(o, new WeakRef(o), o);
        map.set(o, new WeakRef(o));
        more.set(o, { r, w: new WeakRef(o) });
    }
})();
await step();
std.gc();
await step();

// many of them: the time is in proportion to their number
function time(n) {
    const r = new FinalizationRegistry(() => {}), list = Array.from({ length: n }, () => ({}));
    let best = Infinity;

    for (let k = 0; k < 3; k++) {
        const t = performance.now();

        for (const o of list)
            r.register(o, 0, o);
        for (const o of list)
            assert(r.unregister(o), true);
        best = Math.min(best, performance.now() - t);
    }
    return best;
}
time(2000);
// on a busy machine one of the two can be interrupted, but not each time
let few, many, tries = 0;
do {
    few = time(2000);
    many = time(32000);
} while (many >= few * 16 * 12 + 50 && ++tries < 10);
assert(tries < 10, true, `2000: ${few} ms, 32000: ${many} ms`);
