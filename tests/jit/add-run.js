/* constructors that add many fields one after the other */
var keep = [], G = 7, S = "text", proto_set = 0;
function N(a, b, i) { this.a = a; this.b = b; this.c = null; this.d = null; this.e = null; this.f = i * 0.5; this.g = G; this.h = S; this.i = null; this.j = null; this.k = a; this.l = undefined; this.m = undefined; this.n = 1; this.o = 1; this.p = 1; this.q = "x"; this.r = b; }
function show(o) { var s = ""; for (var k in o) s += k + "=" + (o[k] && typeof o[k] === "object" ? JSON.stringify(o[k]) : String(o[k])) + " "; return s; }
var o, s = 0;
for (var i = 0; i < 5000; i++) { o = new N({ v: i }, [i], i); if (i % 50 === 0) keep.push(o); s += o.a.v + o.r[0] + o.f + o.g; }
print(show(o), s, show(keep[37]), keep.length);
/* a different start: an object that is old, has fields already, or is watched */
function add(o, v) { o.x = v; o.y = null; o.z = null; o.w = v; return o; }
var olds = []; for (i = 0; i < 300; i++) olds.push({ first: i });
for (i = 0; i < 300; i++) add(olds[i], { n: i }); for (i = 0; i < 3000; i++) o = add({ first: i }, [i]);
print(show(olds[7]), show(olds[299]), show(o));
add(globalThis, "glob"); print(globalThis.x, globalThis.w, x + w, Object.keys(globalThis).indexOf("z") > 0);
var gs = 0; function rg() { return typeof y + z; } for (i = 0; i < 500; i++) gs = rg(); print(gs);
/* the fields after they may not be plain any more */
function M(v) { this.one = v; this.two = v; this.three = null; this.four = null; }
for (i = 0; i < 3000; i++) o = new M(i); print(show(o));
Object.defineProperty(M.prototype, "two", { set: function (v) { proto_set++; }, configurable: true }); o = new M(5); print(show(o), proto_set);
delete M.prototype.two; o = new M(6); print(show(o)); Object.defineProperty(Object.prototype, "three", { value: 1, writable: false, configurable: true });
/* read-only on the prototype: left out in sloppy code, a TypeError in strict code */
var strict = (function () { return this === undefined; })(); try { o = new M(6); print(strict || o.hasOwnProperty("three")); } catch (e) { print(strict ? false : e.name); } delete Object.prototype.three; for (i = 0; i < 500; i++) o = new M(i); print(show(o));
class A { constructor(v) { this.p = v; this.q = v; } } class B extends A { constructor(v) { super(v); this.r = null; this.s = null; this.t = v; } }
for (i = 0; i < 3000; i++) { o = new B({ i }); if (i % 100 === 0) keep.push(o); } print(show(o), show(keep[110]));
function leak(v) { this.a1 = v; globalThis.leaked = this; this.a2 = v; this.a3 = G; this.a4 = G; } for (i = 0; i < 2000; i++) o = new leak(i); print(show(leaked), leaked === o);
function twelve(v) { var o = {}; o.a = v; o.b = v; o.c = null; o.d = null; o.e = null; o.f = null; o.g = null; o.h = null; o.i = null; o.j = null; o.k = null; o.l = v; return o; } for (i = 0; i < 3000; i++) o = twelve("v" + i); print(show(o));
