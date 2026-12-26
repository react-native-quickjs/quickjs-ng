// Traps called straight from compiled code, and Reflect inside them: receivers, handlers with more traps, and targets that change while a trap runs.
const log = typeof print === "function" ? print : console.log;
function tryit(f) { try { return f(); } catch (e) { return e.name; } }
function hot(f, n, a, b, c) { let r; for (let i = 0; i < n; i++) r = f(a, b, c); return r; }
const read = o => o.x, elem = (o, k) => o[k], has = (o, k) => k in o;
const write = (o, v) => { "use strict"; o.x = v; return o.x; }, put = (o, k, v) => { "use strict"; o[k] = v; return o[k]; };
const loose = new Function("o", "v", "o.x = v; return o.x");

// what most libraries do: a handler of a class, everything through Reflect
class Base { get(t, k, r) { Base.gets++; return Reflect.get(t, k, r); } }
class Handler extends Base {
    set(t, k, v, r) { const old = t[k], ok = Reflect.set(t, k, v, r); if (old !== v) Handler.changes++; return ok; }
    has(t, k) { return Reflect.has(t, k); }
}
Base.gets = Handler.changes = 0;
const sym = Symbol("s"), proto = { inherited: "i", get full() { return this.x + "/" + this.y; }, set half(v) { this.x = v / 2; } };
const target = Object.assign(Object.create(proto), { x: 1, y: 2, [sym]: "sym" }), p = new Proxy(target, new Handler());
log(hot(read, 3000, p), hot(elem, 3000, p, "inherited"), hot(elem, 3000, p, "full"), hot(elem, 3000, p, sym), hot(elem, 3000, p, "none"), Base.gets);
for (let i = 0; i < 3000; i++) { write(p, i); put(p, "k" + i % 7, i); put(p, sym, i); }
p.half = 10; log(target.x, target.k3, target[sym], Handler.changes, Object.keys(target).join());
log(hot(has, 3000, p, "x"), hot(has, 3000, p, "inherited"), hot(has, 3000, p, "nothing"), hot(has, 3000, p, sym), hot(has, 100, p, 3));

// other traps hear of Reflect.set with the proxy as receiver
for (const extra of ["getOwnPropertyDescriptor", "defineProperty"]) {
    let heard = 0;
    const h = { set: (t, k, v, r) => Reflect.set(t, k, v, r), [extra](...a) { heard++; return Reflect[extra](...a); } }, t = { x: 0 }, q = new Proxy(t, h);
    log(extra, hot(write, 2000, q, 5), t.x, heard);
}
// ... and a trap that comes later, on the handler's prototype
{
    let heard = 0; const hp = {}, h = Object.create(hp, { set: { value: (t, k, v, r) => Reflect.set(t, k, v, r) } }), q = new Proxy({ x: 0 }, h);
    hot(write, 2000, q, 1); hp.defineProperty = (t, k, d) => { heard++; return Reflect.defineProperty(t, k, d); }; hot(write, 100, q, 2); log("later", heard, q.x);
}
// Reflect.set with other receivers: an object of its own, another proxy of the target, a fixed or frozen property, a setter, a primitive
const own = { x: 1 }, other = { x: 2 }, twin = new Proxy(own, {});
log(hot(Reflect.set, 500, own, "x", 3), own.x, hot(() => Reflect.set(own, "x", 4, other), 500), own.x, other.x, hot(() => Reflect.set(own, "x", 5, twin), 500), own.x);
const ro = Object.defineProperty({}, "x", { value: 1 });
log(hot(() => Reflect.set(ro, "x", 5, new Proxy(ro, {})), 500), ro.x, hot(() => Reflect.set(own, "x", 9, 1), 500), own.x, hot(() => Reflect.set([1, 2], "length", 1), 500));
log(hot(() => Reflect.get(proto, "full", { x: "a", y: "b" }), 500), hot(() => Reflect.get([4, 5], "length"), 500), hot(() => Reflect.get([4, 5], "1"), 500),
    hot(() => Reflect.has([4, 5], "1"), 500), hot(() => Reflect.has(new Uint8Array(1), "0"), 500), tryit(() => Reflect.get(1, "x")), tryit(() => Reflect.has("a", "length")));

// a trap that writes to its parameters, keeps them, or calls itself through the receiver
let kept = []; const greedy = new Proxy({ x: { deep: 1 } }, { get(t, k, r) { const v = t[k]; if (kept.length < 3) kept.push(t, k, r); t = k = r = null; return v; } });
log(hot(read, 3000, greedy).deep, kept[0].x.deep, kept[1], kept[2] === greedy);
let fresh = 0; const made = new Proxy({}, { get(t, k) { fresh++; return { k, a: [fresh] }; } }); let sum = 0;
for (let i = 0; i < 20000; i++) { const o = made.x; sum += o.a[0] + o.k.length; } log(sum, fresh);

// the target gets a fixed property, or the proxy is revoked, while the trap runs
let n = 0; const shifty = {}, sp = new Proxy(shifty, { get(t, k) { if (++n === 2500) Object.defineProperty(t, k, { value: "fixed" }); return "said"; }, has(t, k) { return false; } });
log(tryit(() => hot(read, 3000, sp)), n, tryit(() => has(sp, "x")), has(sp, "y"));
let m = 0; const rv = Proxy.revocable({ x: 1 }, { get(t, k) { if (++m === 2500) rv.revoke(); return t[k]; } }); log(tryit(() => hot(read, 3000, rv.proxy)), m);
Object.preventExtensions(shifty); log(tryit(() => has(sp, "x")), tryit(() => has(new Proxy(Object.preventExtensions({ x: 1 }), { has: () => 0 }), "x")));

// refused stores, strict and not; exceptions out of each trap
const no = new Proxy({ x: 1 }, { set: () => false }); log(tryit(() => hot(write, 3000, no, 2)), hot(loose, 3000, no, 2), tryit(() => put(no, 3, 2)));
const bad = new Proxy({}, { get() { throw new RangeError(); }, set() { throw new SyntaxError(); }, has() { throw new EvalError(); } });
log(tryit(() => read(bad)), tryit(() => write(bad, 1)), tryit(() => has(bad, "x")), tryit(() => elem(bad, 1)), tryit(() => put(bad, 1, 1)));

// arrays: indices, holes, the length, methods that go through the traps
const list = new Proxy([1, 2, 3], new Handler()); let total = 0;
for (let i = 0; i < 2000; i++) for (let j = 0; j < list.length; j++) total += list[j];
for (let i = 0; i < 500; i++) list[i % 5] = i;
log(total, list.length, list.join(), list.map(v => v + 1).join(), 1 in list, 9 in list, "length" in list, list.push(7), list.length, tryit(() => { list.length = 2; return list.join(); }));
// traps of every kind of function
const kinds = { native: Reflect.get, bound: function (a, t, k) { return a + t[k]; }.bind(null, "b"), arrow: (t, k) => t[k], async: async (t, k) => t[k], generator: function* (t, k) { yield t[k]; }, rest: (...a) => a.length,
    args() { return arguments.length + arguments[1]; }, proxy: new Proxy((t, k) => "p" + t[k], {}) };
for (const k in kinds) { const q = new Proxy({ x: 6 }, { get: kinds[k] }), v = hot(read, 1000, q); log(k, typeof v === "object" ? Object.prototype.toString.call(v) : v); }
