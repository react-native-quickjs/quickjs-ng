/* a getter that one object has itself, on a shape of its own */
function log(x) { print(typeof x === "string" ? x : JSON.stringify(x)); }
var o = { a: 1 }; Object.defineProperty(o, "p", { get: function () { return this.a + 1; }, configurable: true });
delete o.zz; for (var i = 0; i < 40; i++) o["k" + i] = i; for (i = 0; i < 40; i += 2) delete o["k" + i];
function rd(x) { return x.p; }
var t = 0; for (i = 0; i < 2000; i++) t += rd(o); log(t);
o.a = 5; log(rd(o));
Object.defineProperty(o, "p", { get: function () { return "other"; }, configurable: true }); log(rd(o));
for (i = 0; i < 500; i++) rd(o); log(rd(o));
Object.defineProperty(o, "p", { value: 7, configurable: true, writable: true }); log(rd(o)); o.p = 8; log(rd(o));
for (i = 0; i < 500; i++) rd(o); delete o.p; log(String(rd(o)));
log(String(rd({ p: 3 })) + rd({ get p() { return 4; } }));
/* a C function as an object's own getter, and as a setter */
var m = new Map([[1, 2]]), size = Object.getOwnPropertyDescriptor(Map.prototype, "size").get;
Object.defineProperty(m, "own", { get: size }); for (i = 0; i < 30; i++) m["x" + i] = i; for (i = 0; i < 30; i += 3) delete m["x" + i];
function ro(x) { return x.own; }
for (i = 0; i < 1000; i++) t = ro(m); log(t); m.set(5, 5); log(ro(m));
try { ro(Object.defineProperty({}, "own", { get: size })); } catch (e) { log(e.name); }
var d = {}; Object.defineProperty(d, "proto", Object.getOwnPropertyDescriptor(Object.prototype, "__proto__"));
function sp(x, v) { x.proto = v; return x.proto; }
var P = { inh: 1 }; for (i = 0; i < 600; i++) sp(d, i & 1 ? P : null); log(d.inh); try { sp(P, P); log("no"); } catch (e) { log(e.name); } log(sp(d, 5) === P);
var u8 = new Uint8Array(4); function bl(x) { return x.byteLength; } for (i = 0; i < 600; i++) t = bl(u8); log(t); try { bl(null); } catch (e) { log(e.name); }
