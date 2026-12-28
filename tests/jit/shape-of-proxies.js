// objects that answer for names themselves, at places that saw only ordinary objects with the same prototype and the same fields
const K = Symbol("k"), W = 30000;
function assert(a, b, what) { if (a !== b) throw new Error(what + ": " + String(a) + " instead of " + String(b)); }
const t = { [K]: 1, name: 2, m() { return 3; } }, has = () => new Proxy(t, {}), traps = () => new Proxy({}, { get: (o, k) => k === K ? 1 : k === "m" ? () => 3 : 2, has: () => true, getOwnPropertyDescriptor: (o, k) => ({ value: 2, configurable: true }) });
const make = (body) => new Function("K", "return (o) => " + body)(K);   // code of its own for each
const reads = { "K in o": true, "'name' in o": true, "o[K]": 1, "o.name": 2, "o['name']": 2, "o?.name": 2, "o.name === undefined": false, "o.m?.()": 3, "Object.hasOwn(o, 'name')": true };
for (const [body, want] of Object.entries(reads))
    for (const n of [300, 3000, W]) for (const other of [has, traps]) {
        const f = make(body), bare = Object.create(null), p = other();
        const none = f(bare);
        for (let i = 0; i < n; i++) f(bare);
        assert(f(p), want, body + " after " + n);
        assert(f(bare), none, body + " again");
        for (let i = 0; i < n; i++) assert(f(i & 1 ? p : bare), i & 1 ? want : none, body + ", both in turn");
    }
for (const [body, look, want] of [["(o.name = 5, 0)", "name", 5], ["(o[K] = 5, 0)", K, 5]])
    for (const n of [300, 3000, W]) {
        const f = make(body), to = { name: 2, [K]: 1 }; let seen = 0;
        for (let i = 0; i < n; i++) f(Object.create(null));
        f(new Proxy(to, {})); assert(to[look], want, body + " after " + n);
        f(new Proxy({}, { set: () => (seen++, true) })); assert(seen, 1, body + ", the trap after " + n);
    }
{   // a name that is an index: strings and arguments answer for it, an object made to look like them does not
    const like = Object.create(String.prototype, { length: { value: 2 } }), str = new String("ab");
    const args = (function (a) { return arguments; })("x"), plain = Object.create(Object.getPrototypeOf(args), Object.getOwnPropertyDescriptors((function (a) { return arguments; })()));
    for (const [body, none, a, b] of [["o['0']", undefined, "a", "x"], ["'0' in o", false, true, true], ["o[0]", undefined, "a", "x"]]) {
        const f = make(body), g = make(body);
        for (let i = 0; i < W; i++) { assert(f(like), none, body + " like a string"); assert(g(plain), none, body + " like arguments"); }
        assert(f(str), a, body + " of a string"); assert(g(args), b, body + " of arguments");
    }
}
{   // private fields of a proxy, which are its own, and fields added one after the other to both kinds
    class Give { constructor(o) { return o; } }
    class Mark extends Give { #x = 7; #y = 8; static get(o) { return o.#x + o.#y; } static has(o) { return #x in o; } }
    const marked = [], other = [];
    for (let i = 0; i < 2000; i++) { const p = has(), b = Object.create(null); new Mark(p); new Mark(b); marked.push(p, b); other.push(has(), Object.create(null)); }
    for (let i = 0; i < W; i++) { const k = i % marked.length; assert(Mark.get(marked[k]), 15, "a private field"); assert(Mark.has(marked[k]), true, "is there"); assert(Mark.has(other[k]), false, "is not there"); assert(marked[k].name, k & 1 ? undefined : 2, "a name beside it"); }
}
