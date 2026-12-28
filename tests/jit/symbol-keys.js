// `o[key]` where the key is a symbol or a string in a variable: reads, stores, new properties, and all that is not the plain case.
const same = (a, b, what) => { if (!Object.is(a, b)) throw new Error(what + ": " + String(a) + ", not " + String(b)); };
const N = 20000, kA = Symbol("a"), kB = Symbol("b"), kC = Symbol("c"), name = "state";

class S { constructor() { this.x = 1; this[kA] = 1; this[kB] = null; this.state = 0; } }
const get = (o, k) => o[k], put = (o, k, v) => { o[k] = v; }, inc = (o) => { o[kA]++; }, fresh = (i) => { const r = { a: 1 }; r[kA] = i; r[kB] = r; return r; };

const s = new S();
for (let i = 0; i < N; i++) { inc(s); put(s, kB, i); same(get(s, kB), i, "store and load"); s[name] += 2; }
same(s[kA], N + 1, "count");
same(s.state, 2 * N, "a string in a variable");
for (let i = 0; i < N; i++) { const r = fresh(i); same(r[kA], i, "new"); same(r[kB], r, "new, second"); }
same(Object.getOwnPropertySymbols(fresh(1)).length, 2, "symbols");
same(Object.keys(fresh(1)).join(), "a", "names");

// another key at the same place, a string of the same text, and other kinds of keys
same(get(s, kA), N + 1, "other symbol");
same(get(s, "st" + ["ate"].join("")), 2 * N, "made string");
same(get(s, kC), undefined, "not there");
same(get([7, 8], 1), 8, "index");
same(get("xyz", 2), "z", "string");
let threw = 0;
for (const v of [null, undefined]) try { get(v, kA); } catch (e) { threw += e instanceof TypeError; }
same(threw, 2, "no object");
same(get(5, Symbol.iterator), undefined, "number");
same(typeof get([], Symbol.iterator), "function", "array");

// other shapes at one place
const shapes = (o) => o[kA];
const list = [{ [kA]: 1 }, { b: 1, [kA]: 2 }, { b: 1, c: 2, [kA]: 3 }, { d: 1, [kA]: 4 }, { e: 1, [kA]: 5 }, { f: 1, g: 1, [kA]: 6 }];
for (let i = 0; i < N; i++) same(shapes(list[i % 3]), i % 3 + 1, "three shapes");
for (let i = 0; i < N; i++) same(shapes(list[i % 6]), i % 6 + 1, "six shapes");
same(shapes(new S()), 1, "a later one");

// accessors, the prototype, constants
const read = (o) => o[kC], write = (o, v) => { "use strict"; o[kC] = v; };
for (let i = 0; i < N; i++) { const o = { [kC]: i }; same(read(o), i, "own"); write(o, i + 1); same(read(o), i + 1, "own, stored"); }
let calls = 0;
const acc = { get [kC]() { calls++; return this.v; }, set [kC](v) { calls++; this.v = v; } };
for (let i = 0; i < 200; i++) { write(acc, i); same(read(acc), i, "accessor"); }
same(calls, 400, "calls");
const child = Object.create({ [kC]: "up" });
for (let i = 0; i < 200; i++) same(read(child), "up", "from the prototype");
write(child, "own");
same(read(child), "own", "covered");
same(Object.getPrototypeOf(child)[kC], "up", "the prototype keeps its own");
const error = (f) => { try { f(); } catch (e) { return e.constructor; } };
same(error(() => write(Object.freeze({ [kC]: 1 }), 2)), TypeError, "frozen");
same(error(() => write(Object.defineProperty({}, kC, { value: 1 }), 2)), TypeError, "constant");
same(error(() => write(Object.preventExtensions({}), 2)), TypeError, "no new properties");

// a store that added a property has to ask again when a prototype gets a setter or a constant of that name
class P {} class Q extends P {}
const add = (o, v) => { o[kB] = v; return o; };
for (let i = 0; i < N; i++) same(add(new Q(), i)[kB], i, "add");
let set = null;
Object.defineProperty(P.prototype, kB, { set(v) { set = v; }, get() { return "got"; }, configurable: true });
for (let i = 0; i < 200; i++) { const o = add(new Q(), i); same(set, i, "setter"); same(Object.getOwnPropertySymbols(o).length, 0, "nothing added"); same(o[kB], "got", "getter"); }
delete P.prototype[kB];
for (let i = 0; i < 200; i++) same(Object.getOwnPropertySymbols(add(new Q(), i)).length, 1, "added again");

// the same shape, but nothing may be added; and an object others inherit from, whose new property has to be found
for (let i = 0; i < 200; i++) { const o = Object.preventExtensions(new Q()); let e; try { add(o, i); } catch (x) { e = x; } same(o[kB], undefined, "not extensible"); same(e === undefined || e instanceof TypeError, true, "error"); same(add(new Q(), i)[kB], i, "extensible"); }
const look = (o) => o[kB];
for (let i = 0; i < 200; i++) {
    const up = new Q(), down = Object.create(up);
    same(look(down), undefined, "before");
    add(up, i);
    same(look(down), i, "in the prototype");
}
for (const o of [Object.create(null), {}]) { const at = "__proto__", v = {}; for (let i = 0; i < 3; i++) o[at] = v; same(Object.getPrototypeOf(o), Object.keys(o).length ? null : v, "__proto__"); }

// a property that goes and comes back
const gone = new S();
for (let i = 0; i < 200; i++) { delete gone[kB]; same(get(gone, kB), undefined, "deleted"); put(gone, kB, i); same(get(gone, kB), i, "back"); }

// objects that answer themselves
const log = [];
const proxy = new Proxy({ [kA]: 1 }, { get(t, k) { log.push(k); return t[k]; }, set(t, k, v) { log.push(k); t[k] = v; return true; } });
for (let i = 0; i < 100; i++) { put(proxy, kA, i); same(get(proxy, kA), i, "proxy"); }
same(log.length, 200, "traps");
class Bytes extends Uint8Array { constructor(n) { super(n); this[kA] = n; } more() { return ++this[kA]; } }
for (let i = 0; i < N; i++) same(new Bytes(3).more(), 4, "typed array");
class L extends Array { constructor() { super(); this[kA] = 0; } add(v) { this.push(v); this[kA]++; return this; } }
for (let i = 0; i < N; i++) same(new L().add(i).add(i)[kA], 2, "array");

// values of several types, and an object that is only a key's holder
const mixed = { [kA]: 0 }, kinds = [1, 1.5, "s", null, undefined, mixed, true, 10n];
for (let i = 0; i < N; i++) { put(mixed, kA, kinds[i & 7]); same(get(mixed, kA), kinds[i & 7], "types"); }
print("ok");
