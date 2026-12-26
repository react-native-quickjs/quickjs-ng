// for-of and patterns over iterators whose `next` is a function of the program: every kind of result object, and what throws where.
const log = typeof print === "function" ? print : console.log;
const over = next => ({ [Symbol.iterator]() { return { i: 0, next, return() { log("closed at", this.i); return {}; } }; } });
const sum = o => { let s = 0; for (const v of o) s += v; return s; };
const tryIt = f => { try { return f(); } catch (e) { return "threw " + (e instanceof TypeError ? "TypeError" : e); } };
const plain = over(function () { return this.i < 10 ? { value: this.i++, done: false } : { value: 99, done: true }; });
const swapped = over(function () { return this.i < 10 ? { done: false, value: this.i++ } : { done: true }; });
const nodone = over(function () { return this.i < 10 ? { value: this.i++ } : { done: 1 }; });
const same = over(function () { this.r ||= { value: 0, done: false }; this.r.value = this.i++; this.r.done = this.i > 10; return this.r; });
const order = [];
const getters = over(function () { const i = this.i++; return { get done() { order.push("d" + i); return i > 2 ? "yes" : ""; }, get value() { order.push("v" + i); return i; } }; });
const proto = over(function () { return Object.create({ value: this.i, done: this.i++ > 4 }); });
const proxy = over(function () { return new Proxy({ value: this.i, done: this.i++ > 4 }, {}); });
const objects = over(function () { return { value: { x: this.i }, done: this.i++ > 20 }; });
for (let k = 0; k < 400; k++) { sum(plain); sum(swapped); sum(nodone); sum(same); sum(proto); }
log(sum(plain), sum(swapped), sum(nodone), sum(same), sum(getters), order.join(), sum(proto), sum(proxy));
let t = 0; for (let k = 0; k < 200; k++) for (const { x } of objects) t += x; log(t);
const bad = [over(() => 1), over(() => undefined), over(() => { throw "next"; }), over(() => ({ get done() { throw "done"; } })), over(() => ({ get value() { throw "value"; } })), over(5)];
for (let k = 0; k < 60; k++) for (const b of bad) if (k < 59) tryIt(() => sum(b)); else log(tryIt(() => sum(b)));
const first = o => { for (const v of o) if (v === 3) return v; }, boom = o => { for (const v of o) if (v === 2) throw "body"; };
const quiet = { [Symbol.iterator]() { let i = 0; return { next: () => ({ value: i++, done: i > 6 }) }; } };
for (let k = 0; k < 400; k++) { first(quiet); tryIt(() => boom(quiet)); }
log(first(plain), tryIt(() => boom(plain)));
const pat = o => { const [a, , b, ...c] = o; return a + "," + b + "," + c.join(); }, skip = o => { const [, , x] = o; return x; };
for (let k = 0; k < 400; k++) { pat(quiet); skip(quiet); }
const seen = []; const lazy = { [Symbol.iterator]() { let i = 0; return { next: () => ({ get value() { seen.push(i); return i; }, done: i++ > 5 }) }; } };
log(pat(quiet), skip(quiet), pat(lazy), seen.join()); seen.length = 0; log(skip(lazy), seen.join());
// the last round of a loop ends an iterator that is asked no more, and `next` may be another function each time it is fetched
let asked = 0; const counted = { [Symbol.iterator]() { let i = 0; return { get next() { asked++; return () => ({ value: i, done: i++ > 3 }); } }; } };
for (let k = 0; k < 100; k++) sum(counted); log(asked);
function* mixed() { yield* quiet; yield 5; } let m = 0; for (let k = 0; k < 200; k++) for (const v of mixed()) m += v; log(m);
class Tree { constructor(l, v, r) { this.l = l; this.v = v; this.r = r; }
  [Symbol.iterator]() { const st = []; let n = this; return { next() { while (n) { st.push(n); n = n.l; } if (!st.length) return { value: undefined, done: true }; const t = st.pop(); n = t.r; return { value: t.v, done: false }; } }; } }
const build = (a, b) => a > b ? null : new Tree(build(a, (a + b >> 1) - 1), a + b >> 1, build((a + b >> 1) + 1, b)); const tree = build(1, 500);
let u = 0; for (let k = 0; k < 40; k++) for (const v of tree) u = u * 31 + v | 0; log(u);
