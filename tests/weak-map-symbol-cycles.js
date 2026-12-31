/* An entry of a WeakMap whose key is a symbol goes when nothing but its own value names the symbol. */
import * as std from "qjs:std";
import { assert } from "./assert.js";

const alive = (refs) => refs.filter((r) => r.deref() !== undefined).length;
const step = () => new Promise((ok) => ok()).then(() => {});
const map = new WeakMap(), other = new WeakMap();
const gone = [], chain = [], held = [], keep = [], both = [];

(function () {
    for (let i = 0; i < 100; i++) {
        const s = Symbol("s" + i), v = { s };                   // the value names its key

        map.set(s, v);
        gone.push(new WeakRef(v));

        const a = Symbol("a"), b = Symbol("b"), va = { b }, vb = { a };     // two entries name each other's key

        map.set(a, va);
        map.set(b, vb);
        chain.push(new WeakRef(va), new WeakRef(vb));

        const k = Symbol("k"), vk = { k, deep: { k } };         // somebody else names the key, too

        map.set(k, vk);
        keep.push(k);
        held.push(new WeakRef(vk));

        const t = Symbol("t"), vt = { t }, wt = [t];            // one key, two maps

        map.set(t, vt);
        other.set(t, wt);
        both.push(new WeakRef(vt), new WeakRef(wt));
    }
})();
for (let i = 0; i < 2; i++) {
    await step();
    std.gc();
    assert(alive(gone), 0, "values that name their key");
    assert(alive(chain), 0, "entries that name each other");
    assert(alive(both), 0, "a key of two maps");
    assert(alive(held), 100, "keys that are used");
}
(function () {      // no variable of this level keeps the last one
    for (const k of keep)
        assert(map.get(k).deep.k === k);
})();

// alive only through the value of another entry whose key is alive
{
    const first = Symbol("first");

    (function () {
        let k = first;

        for (let i = 0; i < 3000; i++) {
            const next = Symbol("n" + i);

            map.set(k, { next });
            k = next;
        }
        map.set(k, { next: null });
    })();
    // a chain that is garbage, longer than any number of rounds, and one through maps that only the entry before leads to
    const lost = [];
    (function () {
        let k = Symbol("start"), m = map;
        const start = k;

        for (let i = 0; i < 3000; i++) {
            const v = { next: Symbol("l" + i), start };

            map.set(k, v);
            lost.push(new WeakRef(v));
            k = v.next;
        }
        k = Symbol("maps");
        for (let i = 0; i < 10; i++) {
            const v = { next: Symbol("m" + i), map: new WeakMap() };

            m.set(k, v);
            lost.push(new WeakRef(v));
            k = v.next;
            m = v.map;
        }
    })();
    await step();
    std.gc();
    assert(alive(lost), 0, "chains that nothing leads to");
    let n = 0;
    for (let k = first; k !== null; k = map.get(k).next)
        n++;
    assert(n, 3001);
}
keep.length = 0;
for (let i = 0; i < 2; i++) {       // a word that a call left on the native stack may name the last one once
    await step();
    std.gc();
}
assert(alive(held), 0, "keys that nothing names any more");
