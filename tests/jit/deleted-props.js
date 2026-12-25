// Reads of objects that have lost properties, own and inherited, by name, by key and through many shapes.
const log = typeof print === "function" ? print : console.log;
function mk(i) { const o = { a: i, b: 2, c: 3, ["k" + i % 40]: i }; delete o.b; return o; }
const read = o => o.c, readB = o => o.b, readP = o => o.fromProto, readG = o => o.getter, key = (o, k) => o[k];
let s = 0, gets = 0;
for (let i = 0; i < 6000; i++) { const o = mk(i); s += read(o) + (readB(o) === undefined ? 1 : 100) + key(o, "a") + key(o, "k" + i % 40); }
log(s);
const proto = { fromProto: 1, extra: 2, get getter() { gets++; return this.c; } }; delete proto.extra;
s = 0; for (let i = 0; i < 6000; i++) { const o = Object.setPrototypeOf(mk(i), proto); s += readP(o) + readG(o) + (key(o, "extra") === undefined ? 1 : 50); if (i === 3000) proto.fromProto = 10; if (i === 4000) delete proto.fromProto, proto.fromProto = 5; if (i === 5000) proto.extra = 7; }
log(s, gets);
// one object that loses and gains properties while it is read
const one = { x: 1, y: 2, z: 3 }; s = 0;
for (let i = 0; i < 9000; i++) { if (i % 7 === 0) delete one.y; if (i % 7 === 3) one.y = i; if (i % 101 === 0) { delete one.x; one.x = i; } s += (one.y === undefined ? 1 : one.y) + one.x + one.z; }
log(s, Object.keys(one).join());
Object.defineProperty(one, "z", { get() { return one.x + 1; }, configurable: true }); s = 0; for (let i = 0; i < 3000; i++) s += one.z; log(s === 3000 * (one.x + 1));
const only = Object.defineProperty({ a: 1, b: 2 }, "w", { set() {}, configurable: true }); delete only.a; let u = 0; for (let i = 0; i < 3000; i++) if (only.w === undefined) u++; log(u);
class Q { constructor() { this.m = 1; this.n = 2; delete this.m; } f() { return this.n; } get g() { return this.n * 2; } }
s = 0; for (let i = 0; i < 6000; i++) { const q = new Q(); s += q.f() + q.g; if (i === 4000) Q.prototype.f = function () { return 100; }; } log(s, JSON.stringify(new Q()), JSON.stringify(mk(5)));
