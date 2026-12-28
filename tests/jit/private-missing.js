// A private name that an object does not have throws a TypeError, in compiled code as well: for reads, stores, methods and getters.
// Each kind of object meets code of its own, for what one place saw before decides how it is compiled
function assert(a, b, what) { if (a !== b) throw new Error(what + ": " + String(a) + " instead of " + String(b)); }
function throws(f, what) {
    try { f(); } catch (e) { if (!(e instanceof TypeError)) throw e; return; }
    throw new Error(what + ": nothing was thrown");
}
const source = `
class K {
    #x = 10;
    #m() { return 7; }
    get #g() { return 8; }
    static get(o) { return o.#x; }
    static set(o, v) { o.#x = v; }
    static bump(o) { o.#x = o.#x + 1; }
    static call(o) { return o.#m(); }
    static getter(o) { return o.#g; }
    static has(o) { return #x in o; }
}
return K;`;
const without = {
    empty: () => ({}), sameProto: (K) => Object.create(K.prototype), sameNames: () => ({ a: 1, x: 2 }), array: () => [], typed: () => new Uint8Array(2),
    proxy: () => new Proxy({}, {}), proxyOfOne: (K) => new Proxy(new K(), {}), func: () => function () { },
};
for (const [name, make] of Object.entries(without))
    for (const every of [40, 700]) {
        const K = new Function(source)();
        for (let i = 0; i < 6000; i++) {
            const o = new K();
            K.set(o, i);
            K.bump(o);
            assert(K.get(o), i + 1, "after a store");
            assert(K.call(o) + K.getter(o), 15, "method and getter");
            assert(K.has(o), true, "in");
            if (i % every !== every - 1)
                continue;
            const p = make(K), keys = Reflect.ownKeys(p).length;
            throws(() => K.get(p), name + ", read");
            throws(() => K.set(p, 1), name + ", store");
            throws(() => K.bump(p), name + ", both");
            throws(() => K.call(p), name + ", method");
            throws(() => K.getter(p), name + ", getter");
            assert(K.has(p), false, name + ", in");
            throws(() => K.get(p), name + ", read after a store");
            assert(Reflect.ownKeys(p).length, keys, name + ", keys");
        }
    }

// private fields on objects of other kinds, given by a base class that returns what it is told to; and those that lack them
const marks = `
class Give { constructor(o) { return o; } }
return class Mark extends Give {
    #y = 1;
    static get(o) { return o.#y; }
    static set(o, v) { o.#y = v; }
};`;
const kinds = { object: (i) => ({ i }), array: (i) => [i], typed: () => new Int8Array(3), proxy: () => new Proxy({}, {}), func: () => function () { } };
for (const [name, make] of Object.entries(kinds)) {
    const Mark = new Function(marks)();
    for (let i = 0; i < 6000; i++) {
        const p = make(i);
        new Mark(p);
        assert(Mark.get(p), 1, name + ", marked");
        Mark.set(p, i);
        assert(Mark.get(p), i, name + ", store to a marked one");
        if (i % 60 === 59) {
            const q = make(i);
            throws(() => Mark.get(q), name + ", read of one that is not marked");
            throws(() => Mark.set(q, 1), name + ", store to one that is not marked");
            throws(() => Mark.get(q), name + ", read after the store");
        }
    }
}
