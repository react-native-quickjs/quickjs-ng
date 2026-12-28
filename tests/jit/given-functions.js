// f.call, f.apply and Reflect.apply with several functions behind one place, with builtins, and with argument lists that are kept somewhere: what is called,
// with which `this` and which arguments, stays right when functions, lengths and elements change after the code was compiled
function assert(a, b, what) { if (!Object.is(a, b)) throw new Error(what + ": " + String(a) + " instead of " + String(b)); }
function throws(type, f, what) {
    try { f(); } catch (e) { if (!(e instanceof type)) throw e; return; }
    throw new Error(what + ": nothing was thrown");
}
// code of its own for each case
const make = (body) => () => new Function("f", "o", "list", "a", body);
const ways = {
    call: [make("return f.call(o, a, 2);"), () => [1, 2]], callNone: [make("return f.call(o);"), () => []], callBare: [make("return f.call();"), () => [], true],
    apply: [make("return f.apply(o, [a, 2]);"), () => [1, 2]], applyKept: [make("return f.apply(o, list);"), (l) => l], applyNone: [make("return f.apply(o);"), () => []],
    reflect: [make("return Reflect.apply(f, o, [a, 2]);"), () => [1, 2]], reflectKept: [make("return Reflect.apply(f, o, list);"), (l) => l],
    rest: [make("return ((...r) => f.apply(o, r))(a, 2);"), () => [1, 2]], reflectRest: [make("return ((...r) => Reflect.apply(f, o, r))(a, 2);"), () => [1, 2]],
};
const tell = (tag) => { "use strict"; return function (...r) { return [tag, this, ...r]; }; };
const fs = [
    function (x, y) { "use strict"; return ["a", this, arguments.length, x, y]; },
    function (x) { "use strict"; return ["b", this, arguments.length, x]; },
    function () { "use strict"; return ["c", this, ...arguments]; },
    tell("d"), tell("e"), { m() { "use strict"; return ["f", this, ...arguments]; } }.m, (function () { "use strict"; return ["g", this, ...arguments]; }).bind("bound"), async function () { }, function* () { yield 1; }, class { static m() { return ["h", this, ...arguments]; } }.m,
];
const o = { o: 1 }, lists = [[1, 2], [], [1], [1, 2, 3], ["x", undefined, null, 4.5]];
const same = (got, f, args, bare, what) => {
    const want = Reflect.apply(f, bare ? undefined : o, args);
    if (!Array.isArray(want)) { assert(Object.getPrototypeOf(got), Object.getPrototypeOf(want), what); return; }
    assert(got.length, want.length, what + ", length");
    for (let i = 0; i < want.length; i++) assert(got[i], want[i], what + ", " + i);
};
for (const [name, [code, args, bare]] of Object.entries(ways)) {
    for (const n of [1, 2, 3, 4, 6, fs.length]) {
        const run = code();
        for (let i = 0; i < 1500 * n; i++) { const f = fs[i % n], l = lists[0]; same(run(f, o, l, 1), f, args(l), bare, name + ", " + n + " functions"); }
        for (const f of fs) for (const l of lists) same(run(f, o, l, 1), f, args(l), bare, name + ", " + n + ", others");
        throws(TypeError, () => run({}, o, [], 1), name + ", no function");
        throws(TypeError, () => run(null, o, [], 1), name + ", null");
        for (let i = 0; i < 2000; i++) { const f = fs[i % n], l = lists[i % lists.length]; same(run(f, o, l, 1), f, args(l), bare, name + ", " + n + ", all lists"); }
    }
}
{   // the list decides at the moment of the call
    const f = make("return f.apply(o, list);")(), g = make("return Reflect.apply(f, o, list);")(), sum = function () { let s = 0; for (const v of arguments) s += v === undefined ? 100 : v; return s; };
    for (const run of [f, g]) {
        const list = [1, 2, 3];
        for (let i = 0; i < 5000; i++) { list[1] = i; assert(run(sum, o, list), 4 + i, "an element that changes"); }
        const holey = [1, , 3]; assert(run(sum, o, holey), 104, "a hole");
        Array.prototype[1] = 7; assert(run(sum, o, holey), 11, "a hole filled from the prototype"); delete Array.prototype[1];
        const short = [1, 2, 3]; short.length = 2; assert(run(sum, o, short), 3, "a shorter one"); short.length = 4; assert(run(sum, o, short), 203, "a longer one");
        assert(run(sum, o, { length: 2, 0: 4, 1: 5 }), 9, "no array"); assert(run(sum, o, new Uint8Array([1, 2, 3])), 6, "a typed array");
        const told = [1, 2, 3]; Object.defineProperty(told, 1, { get() { return 50; } }); assert(run(sum, o, told), 54, "a getter in the list");
        assert(run(sum, o, null === 0 ? [] : [1, 2, 3]), 6, "a new list");
        if (run === f) { assert(run(sum, o, undefined), 0, "undefined"); assert(run(sum, o, null), 0, "null"); } else throws(TypeError, () => run(sum, o, undefined), "undefined");
        throws(TypeError, () => run(sum, o, 5), "a number"); assert(run(sum, o, new Array(2000).fill(1)), 2000, "a long one");
        // a function that changes the list it came from
        const own = [1, 2, 3], eat = function (a, b, c) { own.length = 0; own.push(9, 9, 9, 9); return a + b + c + arguments.length; };
        for (let i = 0; i < 3000; i++) { own.length = 0; own.push(1, 2, 3); assert(run(eat, o, own), 9, "a list that is changed meanwhile"); }
    }
}
{   // builtins behind them
    const cases = [
        ["Math.max", "return Reflect.apply(Math.max, null, [a, 2]);", 2, 1], ["Math.max, kept", "return Math.max.apply(null, list);", 2, 1], ["charCodeAt", "return ''.charCodeAt.call('abc', a);", 98, 1],
        ["push", "const l = []; Array.prototype.push.call(l, a, 2); return l.length;", 2, 1], ["toString", "return Object.prototype.toString.call(list);", "[object Array]", 1],
        ["hasOwnProperty", "return Object.prototype.hasOwnProperty.call(o, 'o');", true, 1], ["slice", "return Array.prototype.slice.call(list, a).length;", 1, 1],
        ["map", "return Array.prototype.map.call(list, (x) => x + a).join();", "2,3", 1], ["call of call", "return f.call.call(f, o, a);", undefined, 1], ["call of apply", "return f.apply.call(f, o, [a, 2])[3];", 1, 1],
    ];
    for (const [name, body, want, a] of cases) { const run = make(body)(); for (let i = 0; i < 4000; i++) { const r = run(fs[0], o, [1, 2], a); if (want !== undefined) assert(r, want, name); else assert(r[0] + r[3], "a1", name); } }
    const f = make("return f.call(o, a);")(), names = ["trim", "toUpperCase", "concat", "slice"].map((n) => String.prototype[n]);
    for (let i = 0; i < 6000; i++) assert(f(names[i % 4], " ab", null, 1), [ "ab", " AB", " ab1", "ab" ][i % 4], "several builtins");
}
{   // what an emitter does
    class E { constructor() { this.events = { __proto__: null }; } emit(type, ...args) { const h = this.events[type]; if (typeof h === "function") { const r = h.apply(this, args); if (r !== undefined) throw r; } else for (let i = 0; i < h.length; ++i) Reflect.apply(h[i], this, args); return true; } }
    let sum = 0;
    const es = Array.from({ length: 7 }, (_, i) => { const e = new E(); e.events.data = i < 5 ? [(a) => { sum += a; }, function (a, b) { sum += b === undefined ? 1 : b; }, (a) => { sum += a | 0; }][i % 3] : [(a) => { sum += a; }, function () { if (this !== e) throw 1; sum += arguments.length; }]; return e; });
    for (let i = 0; i < 20000; i++) es[i % 7].emit("data", 1);
    assert(sum, Array.from({ length: 20000 }, (_, i) => i % 7 < 5 ? 1 : 2).reduce((a, b) => a + b, 0), "emit");
}
