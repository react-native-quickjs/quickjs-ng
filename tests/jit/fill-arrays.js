// arrays made with their length and filled from the start, from the end, with every kind of value; `in` as a condition
var p = typeof print === "function" ? print : console.log, out = [], i;
function fill(n, f) { var a = new Array(n); for (var i = 0; i < n; i++) a[i] = f; return a; }
function ints(n) { var a = new Array(n); for (let i = 0; i < n; i++) a[i] = i; return a; }
function dbls(n) { var a = new Array(n); for (let i = 0; i < n; i++) a[i] = i + 0.5; return a; }
function bools(n) { var a = []; for (let i = 0; i < n; i++) a[i] = i % 3 === 0; return a; }
function objs(n) { var a = new Array(n); for (let i = 0; i < n; i++) a[i] = { i }; return a; }
function mixed(n) { var a = new Array(n); for (let i = 0; i < n; i++) a[i] = i % 4 === 0 ? "s" + i : i % 4 === 1 ? i : i % 4 === 2 ? null : [i]; return a; }
function past(n) { var a = new Array(n); for (let i = 0; i < n + 5; i++) a[i] = i; return a; }
function down(n) { var a = new Array(n); for (let i = n - 1; i >= 0; i--) a[i] = i; return a; }
function gaps(n) { var a = new Array(n); for (let i = 0; i < n; i += 3) a[i] = i; for (let i = 0; i < n; i++) if (!(i in a)) a[i] = -i; return a; }
function count(a, n) { var c = 0; for (var i = -2; i < n; i++) if (i in a) c++; else c += 1000; return c; }
function not(a, n) { var c = 0; for (var i = 0; i < n; i++) if (!(i in a)) c++; return c; }
function val(a, n) { var c = []; for (var i = 0; i < n; i++) c.push(i in a); return c; }
function grow(a, v, k) { try { for (var i = 0; i < k; i++) a[i] = v; } catch (e) { return e.name; } return a.length; }
var ta = new Int16Array(20), holes = [1, , 3, , , 6], sum = (a) => a.length + ":" + a.reduce((x, y) => x + (y && y.i !== undefined ? y.i : Number(y) || 0), 0);
for (i = 0; i < 400; i++) {
    var r = [ints(40), dbls(30), bools(25), objs(20), mixed(23), past(9), down(12), gaps(22), fill(17, undefined), fill(9, null), fill(9, 1.5), fill(9, "x"), fill(0, 1), fill(33, -0)].map(sum);
    r.push(count(ints(10), 12), count(holes, 8), count(ta, 25), not(holes, 7), not(ta, 22), val(holes, 7).join(), val([], 2).join(), Object.is(fill(3, -0)[2], -0));
    if (i % 80 === 0) out.push(r.join(" "));
}
// arrays that must not be written in place
var watched = Object.freeze([1, 2]), fixed = Object.preventExtensions([]), proto = [], sub = new (class extends Array {})(), ro = Object.defineProperty([], "length", { writable: false }), log = [];
for (i = 0; i < 50; i++) out.length < 60 && [watched, fixed, sub, ro].forEach((a) => log.push(grow(a, i, 3), a.length, String(a)));
out.push(log.slice(0, 24).join(" "), log.slice(-12).join(" "));
Object.setPrototypeOf(proto, Array.prototype); var kid = Object.create(proto);
for (i = 0; i < 50; i++) { grow(proto, i, 4); log.push(kid[3], kid.length); }
out.push(log.slice(-4).join());
Object.defineProperty(Array.prototype, 2, { set(v) { out.length < 90 && out.push("set " + v); }, get() { return "g"; }, configurable: true });
out.push(String(ints(4)), String(fill(4, true)), String(val([], 4)), count([1], 4)); delete Array.prototype[2];
out.push(String(ints(4)));
p(out.join("\n"));
