// What a program still holds when it ends: every kind of object, in cycles and with blocks too large for the arenas. The runtime's last
// collection takes all of it down without looking for garbage first; run it with a leak checker to see that nothing stays.
const log = typeof print === "function" ? print : console.log;
const keep = globalThis.keep = {};
keep.self = keep;
keep.big = "x".repeat(300000) + String(Math.random()).slice(0, 0);
keep.wide = "\u1234".repeat(100000);
keep.rope = keep.big + "tail" + keep.wide;
keep.arr = []; for (let i = 0; i < 100000; i++) keep.arr.push(i % 3 ? { i, k: keep, s: "n" + i } : "s" + i);
keep.nums = new Array(200000).fill(1.5);
keep.holes = [, 1, , "two"]; keep.holes[5000] = keep;
keep.many = {}; for (let i = 0; i < 3000; i++) keep.many["key" + i] = [i, "v" + i, keep.many];
keep.fns = []; for (let i = 0; i < 3000; i++) { let a = "cap" + i, b = keep; keep.fns.push(() => [a, b], function g() { return a = g; }); }
keep.acc = { get x() { return keep; }, set x(v) { keep.y = v; } };
keep.map = new Map([[keep, "m"], ["k", keep]]); keep.set = new Set([keep, "s"]);
keep.weak = new WeakMap([[keep, keep.map]]); keep.ref = new WeakRef(keep.map);
keep.buf = new Uint8Array(500000); keep.view = new DataView(keep.buf.buffer);
keep.re = /(a+)(b+)/g; keep.match = keep.re.exec("aabb"); keep.date = new Date(0); keep.sym = Symbol("s"); keep[keep.sym] = keep.sym;
keep.bigint = 123456789012345678901234567890n; keep.err = new Error("e"); keep.err.cause = keep;
class A { #p = keep; static s = keep; get p() { return this.#p; } } class B extends A { constructor() { super(); this.me = this; } }
keep.inst = [new A(), new B(), new B()]; keep.inst[0].next = keep.inst;
keep.gen = (function* () { try { const l = [keep, "g".repeat(70000)]; yield l; yield 2; } finally { log("never"); } })(); keep.gen.next();
keep.wait = (async function () { const l = keep; await new Promise(() => {}); return l; })();
keep.proxy = new Proxy(keep, { get: (t, k) => t[k] }); keep.bound = keep.fns[0].bind(keep, "b".repeat(70000)); keep.iter = keep.arr[Symbol.iterator](); keep.iter.next();
keep.args = (function () { return arguments; })(keep, "z".repeat(70000));
log(Object.keys(keep).length, keep.inst[1].p === keep, keep.fns[2]()[0], keep.rope.length);
