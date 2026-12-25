// Reads and stores by a name that a for-in loop gives: the object of the loop, one of the same shape, others; fields coming and going.
function check(got, want, what) { if (got !== want) throw Error(what + ": " + got + " instead of " + want); }
function copy(o) { var r = {}; for (var k in o) r[k] = o[k]; return r; }
function diff(a, b, valid) { var n = 0, out = null; for (var k in b) { if (!valid[k]) continue; if (a[k] !== b[k]) { (out || (out = {}))[k] = b[k]; n++; } } for (var j in a) if (b[j] === undefined) n += 100; return n + (out ? Object.keys(out).join() : ""); }
var valid = { a: true, b: true, c: { d: 1 }, z: true };
for (var i = 0; i < 3000; i++) {
  var x = { a: i, b: "s", c: i & 3, d: 4 }, y = { a: i, b: "s", c: 1, d: 5 };
  var want = (i & 3) === 1 ? "0" : "1c";
  check(diff(x, y, valid), want, "same shape"); var z = copy(x); check(z.a + z.b + z.c + z.d, x.a + x.b + x.c + x.d, "copy");
  check(diff({ a: 1, q: 2 }, { a: 2, z: 3 }, valid), "102a,z", "other shapes");
}
// the memo of the outer loop is replaced by the inner one
function nest(o, p) { var s = 0; for (var k in o) { for (var j in p) s += p[j] * o[k]; s += o[k]; } return s; }
for (var i = 0; i < 2000; i++) check(nest({ a: 1, b: 2 }, { b: 3, c: 4, d: 5 }), 39, "nested");
// a getter, a setter, a read-only field, an inherited field
var log = [], gs = { p: 1, get g() { log.push("g"); return 7; }, set t(v) { log.push("t" + v); }, last: 2 };
function sum(o) { var s = 0; for (var k in o) { var v = o[k]; s += v === undefined ? 1000 : v; } return s; }
function fill(o, src) { for (var k in src) o[k] = src[k]; return o; }
for (var i = 0; i < 1500; i++) { log.length = 0; check(sum(gs), 1010, "accessors"); check(log.join(), "g", "getter calls"); fill(gs, { t: 3 }); check(log.join(), "g,t3", "setter calls"); }
var frozen = Object.freeze({ a: 1 }); for (var i = 0; i < 1500; i++) { try { fill(frozen, { a: 2, b: 3 }); } catch (e) {} check(frozen.a + "" + frozen.b, "1undefined", "frozen"); }
var base = { h: 5 }, kid = Object.create(base); kid.own = 1; for (var i = 0; i < 1500; i++) check(sum(kid), 6, "inherited");
// changed inside the loop
function drop(o) { var s = ""; for (var k in o) { s += k; if (k === "b") { delete o.c; o.e = 1; } if (k in o) s += o[k]; } return s; }
for (var i = 0; i < 1500; i++) check(drop({ a: 1, b: 2, c: 3, d: 4 }), "a1b2d4", "deleted in the loop");
// numbers as names, arrays, strings
for (var i = 0; i < 1500; i++) { check(sum({ 3: 1, 1: 2, x: 3 }), 6, "indexes"); check(sum([4, 5, , 6]), 15, "array"); var c = fill([], { length: 2, foo: 1 }); check(c.length + c.foo, 3, "array length"); }
// more names than a shape shares
var big = {}; for (var i = 0; i < 300; i++) big["n" + i] = i; for (var i = 0; i < 60; i++) { check(sum(big), 44850, "many"); check(sum(copy(big)), 44850, "many copied"); }
// keys made at run time are not the loop's strings
function dyn(o, a) { return o[a + "x"]; } var dx = { kx: 1, jx: 2 }; for (var i = 0; i < 3000; i++) check(dyn(dx, i & 1 ? "k" : "j"), i & 1 ? 1 : 2, "made");
print("forin-names: ok");
