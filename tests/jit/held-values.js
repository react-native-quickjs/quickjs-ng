// Compiled code holds values without counting them. Here each operation that can run a function of the program does so while the only counted
// reference to a held value goes away in that function, which then allocates over the memory. The value has to be whole afterwards.
const collect = globalThis.gc ?? (() => {});
let sink = [], turn = 0;
function churn() {
    sink = [];
    for (let i = 0; i < 12; i++) sink.push({ tag: "wrong", n: -1 }, ["wrong", -1, 2, 3], "wrong" + i + turn, -1.5 - i, () => -1);
    if (turn % 97 === 0) collect();
}
const kinds = {
    object: (k) => ({ tag: "t" + k, n: k }), array: (k) => [k, "e" + k, { k }], text: (k) => "some longer text that is no literal " + k,
    bigint: (k) => (1n << 90n) + BigInt(k), closure: (k) => { const c = { k }; return () => c.k; }, doubles: (k) => [k + 0.5, k + 1.5],
    rope: (k) => ("left part of a rope " + k).concat("right part of it " + k, " and an end"), boxed: (k) => new Map([[k, { k }]]),
};
function show(v) {
    switch (typeof v) {
    case "string": return v;
    case "bigint": return "" + v;
    case "function": return "f" + v();
    default: return v === null ? "null" : v instanceof Map ? "m" + JSON.stringify([...v]) : JSON.stringify(v);
    }
}
const T = { [Symbol.toPrimitive]: null };
const ops = {
    add: (c) => c.num + 1, sub: (c) => c.num - 1, mul: (c) => 2 * c.num, less: (c) => c.num < 3, equal: (c) => c.num == 7, bits: (c) => c.num | 0, shift: (c) => c.num >>> 1,
    neg: (c) => -c.num, inc: (c) => { let x = c.num; x++; return x; }, power: (c) => c.num ** 2, text: (c) => `${c.str}`, concat: (c) => "a" + c.str, key: (c) => ({ k7: 1 })[c.str],
    keyIn: (c) => c.str in c, getter: (c) => c.got, setter: (c) => { c.set = 1; return 1; }, elem: (c) => c.list[c.str], store: (c) => { c.bag[c.str] = 1; return 1; },
    call: (c) => c.run(), callArgs: (c) => c.run(1, 2, 3, 4, 5), direct: (c) => { const f = c.run; return f.call(c); }, apply: (c) => c.run.apply(c, [1, 2]), spread: (c) => c.run(...c.three),
    make: (c) => typeof new c.Made(1), makeSpread: (c) => typeof new c.Made(...c.three), derived: (c) => typeof new c.Derived(1), fields: (c) => typeof new c.WithField(),
    proxyGet: (c) => c.proxy.a, proxySet: (c) => { c.proxy.a = 1; return 1; }, proxyHas: (c) => "a" in c.proxy, proxyDelete: (c) => delete c.proxy.a, proxyCall: (c) => c.proxyF(1),
    proxyKeys: (c) => Object.keys(c.proxy).length, forIn: (c) => { let n = 0; for (const k in c.proxy) n++; return n; }, instance: (c) => c instanceof c.Has,
    forOf: (c) => { let n = 0; for (const x of c.iter) n += x; return n; }, pattern: (c) => { const [a, b] = c.iter; return a + b; }, rest: (c) => { const [, ...r] = c.iter; return r.length; },
    list: (c) => [0, ...c.iter].length, objSpread: (c) => ({ ...c.got1 }).a, objPattern: (c) => { const { a, ...r } = c.got1; return a; }, optional: (c) => c?.run?.(), tagged: (c) => c.tag`a${1}b`,
    map: (c) => c.three.map(c.back).length, forEach: (c) => { c.three.forEach(c.back); return 1; }, reduce: (c) => c.three.reduce((a, x) => a + c.back(x), 0), filter: (c) => c.three.filter(c.back).length,
    find: (c) => c.three.find(c.back), some: (c) => c.three.some(c.back), every: (c) => c.three.every(c.back), sort: (c) => [3, 1, 2].sort((a, b) => { c.back(); return a - b; }).join(),
    from: (c) => Array.from(c.iter).length, fromMap: (c) => Array.from(c.three, c.back).length, flatMap: (c) => c.three.flatMap(c.back).length, concatSpecies: (c) => c.special.concat([1]).length,
    splice: (c) => c.special.splice(0, 0, 1).length, slice: (c) => c.special.slice(0).length, join: (c) => [c.str, c.str].join(), includes: (c) => "abc".includes(c.str), replace: (c) => "xax".replace("a", c.back),
    replaceAll: (c) => "aaa".replace(/a/g, c.back), split: (c) => "a7b".split(c.str).length, max: (c) => Math.max(1, c.num), floor: (c) => Math.floor(c.num), imul: (c) => Math.imul(c.num, 3), parse: (c) => parseInt(c.str7),
    number: (c) => Number(c.num), string: (c) => String(c.str), char: (c) => String.fromCharCode(c.num), charAt: (c) => "abcdefghij".charAt(c.num), codeAt: (c) => "abcdefghij".charCodeAt(c.num), repeat: (c) => "a".repeat(c.num),
    substring: (c) => "abcdefghij".substring(c.num), typedStore: (c) => { c.typed[1] = c.num; return c.typed[1]; }, typedIndex: (c) => c.typed[c.num], view: (c) => { c.view.setInt16(0, c.num); return c.view.getInt16(c.zero); },
    push: (c) => [].push(c.run()), define: (c) => { Object.defineProperty(c.bag, c.str, { value: 1, configurable: true }); return 1; }, json: (c) => JSON.stringify(c.json), reviver: (c) => JSON.parse("[1]", c.back) === undefined,
    reflect: (c) => Reflect.get(c.proxy, "a"), reflectNew: (c) => typeof Reflect.construct(c.Made, [1]), mapSet: (c) => new Map(c.pairs).size, setEach: (c) => { c.aset.forEach(c.back); return 1; }, gen: (c) => c.gen().next().value,
    genLoop: (c) => { let n = 0; for (const x of c.gen()) n += x; return n; }, bound: (c) => c.bound(), date: (c) => new Date(c.num).getTime(), assign: (c) => Object.assign({}, c.got1).a, freeze: (c) => { let s = ""; for (let i = 0; i < 3; i++) s += c.str; return s; },
};
function world(drop) {
    const back = (x) => { drop(); return 1; };
    class Base { constructor() { drop(); } }
    const typed = new Int32Array(9);
    const w = {
        back, num: { valueOf() { drop(); return 7; } }, zero: { valueOf() { drop(); return 0; } }, str: { toString() { drop(); return "k7"; } }, str7: { toString() { drop(); return "77"; } }, k7: 1,
        get got() { drop(); return 5; }, set set(v) { drop(); }, list: { k7: 3 }, bag: {}, run() { drop(); return 6; }, three: [1, 2, 3], Made: Base, Derived: class extends Base { constructor(a) { super(a); this.a = a; } },
        WithField: class { a = back(); }, proxy: new Proxy({ a: 1 }, { get(t, k) { drop(); return t[k]; }, set() { drop(); return true; }, has() { drop(); return true; }, deleteProperty() { drop(); return true; }, ownKeys(t) { drop(); return Reflect.ownKeys(t); } }),
        proxyF: new Proxy(back, { apply() { drop(); return 2; } }), Has: { [Symbol.hasInstance]() { drop(); return true; } },
        iter: { [Symbol.iterator]() { let i = 0; return { next() { drop(); return { value: i, done: i++ >= 3 }; }, return() { drop(); return {}; } }; } }, get got1() { return { get a() { drop(); return 8; }, b: 1 }; },
        tag() { drop(); return 4; }, special: Object.assign([1, 2], { constructor: { get [Symbol.species]() { drop(); return Array; } } }), typed, view: new DataView(typed.buffer), json: { toJSON() { drop(); return 1; } },
        pairs: { [Symbol.iterator]() { let i = 0; return { next() { drop(); return { value: [i, i], done: i++ >= 2 }; } }; } }, aset: new Set([1, 2]), *gen() { drop(); yield 1; drop(); yield 2; }, bound: back.bind(null, 1),
    };
    return w;
}
// where the value comes from, and what the callback does to that place
const places = {
    field: `const h = { v: make(k) }; box.drop = () => { h.v = null; churn(); }; const v = h.v;`,
    element: `const h = [make(k), 1]; box.drop = () => { h.length = 0; h.push(-1, -2); churn(); }; const v = h[0];`,
    captured: `let h = make(k); box.drop = () => { h = null; churn(); }; const v = h;`,
    shared: `const h = shared; h.v = make(k); box.drop = () => { h.v = 0; delete h.v; churn(); }; const v = h.v;`,
};
let lines = 0, bad = 0;
const box = { drop: null }, shared = {}, W = world(() => box.drop());
for (const [on, op] of Object.entries(ops)) {
    for (const [pn, place] of Object.entries(places)) {
        // every operation in a function of its own, so that each one is compiled with the value live across it
        const run = new Function("make", "box", "shared", "churn", "show", "c", "op", "k", `${place} const u = v; const r = (${op})(c); return r + "/" + show(v) + (u === v);`);
        const names = Object.keys(kinds);
        for (let k = 0; k < 160; k++) {
            turn++;
            const kn = names[k < 100 ? (lines % names.length) : k % names.length], want = show(kinds[kn](k)) + "true";
            const got = run(kinds[kn], box, shared, churn, show, W, op, k);
            if (!got.endsWith("/" + want)) { bad++; if (bad < 20) console.log(on, pn, kn, k, got, "not", want); }
        }
        lines++;
    }
}
console.log(lines, "cases,", bad, "bad");
