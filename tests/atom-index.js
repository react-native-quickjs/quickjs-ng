// A string that is a name knows its number: found again through every way in, after its end as a name, and beside symbols that are held weakly.
const gc = globalThis.gc ?? globalThis.std?.gc ?? (() => {});
function same(a, b, what) { if (!Object.is(a, b)) throw new Error(what + ": " + String(a) + ", not " + String(b)); }

for (let round = 0; round < 5; round++) {
    const o = {}, keys = [];
    for (let i = 0; i < 3000; i++) {
        const k = "n" + round + "_" + i;
        o[k] = i;
        keys.push(k);
    }
    for (let i = 0; i < 3000; i++) {
        same(o[keys[i]], i, "own string");
        same(o["n" + round + "_" + i], i, "equal string");
        same(Object.hasOwn(o, keys[i]), true, "hasOwn");
        same(Reflect.get(o, keys[i]), i, "Reflect.get");
    }
    // the names end, their strings live on, and become names again under other numbers
    for (const k of keys) delete o[k];
    gc();
    const other = {};
    for (let i = 2999; i >= 0; i--) other[keys[i]] = -i;
    for (let i = 0; i < 3000; i++) {
        same(other[keys[i]], i === 0 ? -0 : -i, "a name again");
        same(o[keys[i]], undefined, "deleted");
        same(keys[i] + "x", "n" + round + "_" + i + "x", "text");
    }

    // symbols keep the list of weak references in the same place
    const m = new WeakMap(), s = new WeakSet(), all = [];
    for (let i = 0; i < 200; i++) {
        const y = Symbol("n" + round + "_" + i);
        m.set(y, i); s.add(y); other[y] = i;
        all.push(y, new WeakRef(y));
    }
    gc();
    for (let i = 0; i < 200; i++) {
        same(m.get(all[2 * i]), i, "WeakMap");
        same(s.has(all[2 * i]), true, "WeakSet");
        same(all[2 * i + 1].deref(), all[2 * i], "WeakRef");
        same(other[all[2 * i]], i, "symbol");
    }
    const shared = Symbol.for("n" + round + "_7");
    other[shared] = 1;
    same(Symbol.keyFor(shared), "n" + round + "_7", "keyFor");
    same(other[Symbol.for("n" + round + "_7")], 1, "Symbol.for");
    same(other[keys[7]], -7, "string beside Symbol.for");
    for (const f of [() => m.set(shared, 1), () => s.add(shared), () => new WeakRef(shared)]) {
        let threw = false;
        try { f(); } catch (e) { threw = e instanceof TypeError; }
        same(threw, true, "Symbol.for held weakly");
    }
}
