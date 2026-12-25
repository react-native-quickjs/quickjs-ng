// Reads, writes and `in` through proxies: traps, their absence, the rules about fixed properties, revocation, and handlers that change.
const log = typeof print === "function" ? print : console.log;
function tryit(f) { try { return f(); } catch (e) { return e.name + ": " + (e.message ? "msg" : ""); } }
function hot(f, n, a, b) { let r; for (let i = 0; i < n; i++) r = f(a, b); return r; }
const read = o => o.x, elem = (o, k) => o[k], write = (o, v) => { "use strict"; o.x = v; return 1; }, has = (o, k) => k in o;
let seen = 0;
const plain = { x: 1, y: 2 }, handler = { get(t, k, r) { seen++; return k === "me" ? r : t[k] === undefined ? "none:" + String(k) : t[k] * 10; }, has(t, k) { return k in t || k === "ghost"; }, set(t, k, v) { t[k] = v; return v !== 13; } };
const p = new Proxy(plain, handler);
log(hot(read, 3000, p), hot(elem, 3000, p, "y"), hot(elem, 3000, p, "me") === p, hot(elem, 3000, p, "zz"), hot(elem, 3000, p, Symbol.iterator), hot(elem, 100, p, 5), hot(has, 3000, p, "ghost"), hot(has, 3000, p, "no"), seen);
log(hot(write, 3000, p, 7), plain.x, tryit(() => write(p, 13)), plain.x);
// a trap that is missing, null, added later, inherited, a getter, not a function
const h2 = {}, q = new Proxy({ x: "t" }, h2);
log(hot(read, 3000, q)); h2.get = null; log(hot(read, 3000, q)); h2.get = () => "added"; log(hot(read, 3000, q)); h2.get = () => "changed"; log(read(q)); delete h2.get; log(read(q));
Object.setPrototypeOf(h2, { get: () => "inherited" }); log(hot(read, 3000, q)); Object.setPrototypeOf(h2, null); log(hot(read, 100, q));
let g = 0; Object.defineProperty(h2, "get", { get() { g++; return () => "by getter"; }, configurable: true }); log(hot(read, 3000, q), g);
Object.defineProperty(h2, "get", { value: 5 }); log(tryit(() => read(q)));
// fixed properties of the target
const fixed = Object.defineProperty({}, "x", { value: 3 }), lies = new Proxy(fixed, { get: () => 4, set: () => true, has: () => false }), honest = new Proxy(fixed, { get: () => 3 });
log(tryit(() => hot(read, 3000, lies)), hot(read, 3000, honest), tryit(() => write(lies, 9)), tryit(() => has(lies, "x")), tryit(() => write(lies, 3)));
const noGetter = new Proxy(Object.defineProperty({}, "x", { set() {} }), { get: () => 1 }); log(tryit(() => read(noGetter)));
const noSetter = new Proxy(Object.defineProperty({}, "x", { get() {} }), { set: () => true }); log(tryit(() => write(noSetter, 1)));
let late = {}, lateP = new Proxy(late, { get: () => 8 }); log(hot(read, 3000, lateP)); Object.defineProperty(late, "x", { value: 1 }); log(tryit(() => read(lateP)));
Object.defineProperty(late, "y", { value: 1, writable: true }); log(lateP.y);
// arrays, frozen ones, functions, typed arrays, strings and proxies as targets
const arr = new Proxy([1, 2, 3], { get: (t, k) => k === "length" ? t.length : "e" + String(k) }), frozen = new Proxy(Object.freeze([1, 2]), { get: () => 9 });
log(hot(elem, 3000, arr, 1), arr.length, arr.zz, tryit(() => elem(frozen, 0)), tryit(() => frozen.length), tryit(() => elem(frozen, 7)));
const badLen = new Proxy([1], { get: () => 77 }); log(badLen.length);
const ta = new Proxy(new Uint8Array(2), { get: (t, k) => "t" + String(k) }), st = new Proxy(new String("ab"), { get: () => "s" }), dd = new Proxy(p, { get: (t, k) => "[" + t[k] + "]" });
log(elem(ta, 0), elem(ta, 9), tryit(() => elem(st, 0)), tryit(() => st.length), elem(st, 5), hot(read, 3000, dd));
// revoked, and revoked by its own trap
const rv = Proxy.revocable({ x: 1 }, {}); log(hot(read, 3000, rv.proxy)); rv.revoke(); log(tryit(() => read(rv.proxy)));
// exceptions, and a trap that recurses for ever
const thrower = new Proxy({}, { get() { throw new RangeError("no"); } }); log(tryit(() => hot(read, 3000, thrower)));
const deep = new Proxy({}, { get(t, k, r) { return r[k]; } }); log(tryit(() => read(deep)).split(":")[0].replace("InternalError", "RangeError"));
// a prototype that is a proxy
const child = Object.create(p, { own: { value: 1 } }); log(hot(read, 3000, child), child.own, child.nope, "ghost" in child);
class C { constructor() { return new Proxy(this, { get: (t, k, r) => Reflect.get(t, k, r) }); } get twice() { return this.n * 2; } n = 21; }
const c = new C(); log(hot(o => o.twice, 3000, c), c instanceof C);
// callbacks of builtins
let s = 0; const cb = function (v, i) { s += v * i + (this && this.k || 0); return v > 0; }, data = [3, 1, 2, 5];
for (let i = 0; i < 3000; i++) { data.forEach(cb, { k: 1 }); data.every(cb, { k: 2 }); data.map(cb); }
log(s, [..."cab"].sort((a, b) => a < b ? -1 : 1).join(""), new Map([[1, 2]]).forEach(cb));
class K { constructor() { this.a = 1; } } for (let i = 0; i < 3000; i++) new K(); log(tryit(() => [1].map(K)));
log(tryit(() => hot(() => [1, 2].reduce((a, v) => { if (v === 2) throw new EvalError("cb"); return a; }, 0), 5)));
