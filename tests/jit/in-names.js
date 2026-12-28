// `key in o` with a key that stays the same, compiled from the shapes that came: own, inherited, a getter, a setter alone, nothing; and what changes later
function assert(a, b, what) { if (a !== b) throw new Error(what + ": " + String(a) + " instead of " + String(b)); }
function throws(f, what) {
    try { f(); } catch (e) { if (!(e instanceof TypeError)) throw e; return; }
    throw new Error(what + ": nothing was thrown");
}
const S = Symbol("s"), keys = { symbol: S, string: "name" };
// code of its own for each case
const tester = (key) => new Function("key", "return (o) => key in o;")(key), branch = (key) => new Function("key", "return (o) => { if (key in o) return 1; return 0; };")(key);
class Has { constructor(k) { this[k] = undefined; } }
for (const [kind, K] of Object.entries(keys)) {
    class Getter { get [K]() { throw new Error("the getter was called"); } }
    class Setter { set [K](v) { } }
    class Method { [K]() { } }
    class Below extends Method { }
    const own = () => ({ [K]: 1 }), more = () => ({ a: 1, [K]: 1 }), not = () => ({ a: 1 }), empty = () => ({}), bare = () => Object.create(null);
    const cases = {
        own: [own], undefinedValue: [() => new Has(K)], getter: [() => new Getter()], setter: [() => new Setter()], method: [() => new Below()], inherited: [() => Object.create({ [K]: 5 })],
        not: [not], bare: [bare], array: [() => [1]], func: [() => () => 1], typed: [() => new Uint8Array(1)],
        ownAndNot: [own, not], twoOwn: [own, more], twoNot: [not, empty], oneOfThree: [own, not, empty], twoOfThree: [own, more, not], twoOfFour: [own, more, not, empty],
        many: [own, more, not, empty, bare, () => new Below(), () => ({ x: 1 }), () => ({ y: 1 })], proxyToo: [own, () => new Proxy({ [K]: 1 }, {})],
    };
    for (const [name, makes] of Object.entries(cases))
        for (const make of [tester, branch]) {
            const f = make(K), want = makes.map((m) => Reflect.has(m(), K));
            for (let i = 0; i < 4000; i++) {
                const k = i % makes.length;
                assert(!!f(makes[k]()), want[k], kind + ", " + name);
            }
            // others afterwards, some with the shape of one that came
            assert(!!f(own()), true, name + ", then own");
            assert(!!f(not()), false, name + ", then not");
            assert(!!f(bare()), false, name + ", then bare");
            assert(!!f(new Proxy({ [K]: 1 }, {})), true, name + ", then a proxy that has it");
            assert(!!f(new Proxy({}, { has: () => true })), true, name + ", then a proxy that says so");
            assert(!!f(new Proxy({}, {})), false, name + ", then a proxy without");
            for (const no of [null, undefined, 1, "x", S]) throws(() => f(no), name + ", then no object");
            for (let i = 0; i < 1000; i++) { const k = i % makes.length; assert(!!f(makes[k]()), want[k], kind + ", " + name + ", again"); }
        }
    // a prototype that gets it, loses it, and is replaced
    class P { }
    const f = tester(K), o = new P();
    const hot = (want, what) => { for (let i = 0; i < 3000; i++) assert(f(o), want, kind + ", " + what); };
    hot(false, "before");
    P.prototype[K] = 1; hot(true, "the prototype has it");
    delete P.prototype[K]; hot(false, "and has it no more");
    Object.prototype[K] = 1; hot(true, "far up"); delete Object.prototype[K]; hot(false, "no more far up");
    Object.setPrototypeOf(P.prototype, { [K]: 1 }); hot(true, "a new prototype");
    Object.setPrototypeOf(P.prototype, Object.prototype); hot(false, "the first one again");
    Object.defineProperty(P.prototype, K, { set() { }, configurable: true }); hot(true, "a setter alone");
    delete P.prototype[K];
    o[K] = 0; hot(true, "of its own"); delete o[K]; hot(false, "deleted");
}
// a key that changes
const f = new Function("k", "o", "return k in o;");
for (let i = 0; i < 5000; i++) assert(f(i & 1 ? "a" : S, { a: 1 }), !!(i & 1), "two keys");
for (let i = 0; i < 3000; i++) assert(f("a", { a: 1 }), true, "one key");
assert(f("b", { a: 1 }), false, "another key");
assert(f(0, [1]), true, "an index");
assert(f({ toString: () => "a" }, { a: 1 }), true, "a key that is an object");
