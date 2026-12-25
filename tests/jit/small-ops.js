function log(x) { print(typeof x === "string" ? x : JSON.stringify(x)); }
var vals = [0, -0, NaN, 1, -1, 1.5, "a", "a" + "", "", null, undefined, true, false, {}, [], function () {}, Symbol.iterator, 10n, 1e300, Infinity, -Infinity, 2147483647, -2147483648];
vals.push(vals[13]);
function same(a, b) { return Object.is(a, b); }
function isF(x) { return typeof x === "function" ? 1 : typeof x === "undefined" ? 2 : typeof x !== "function" ? 3 : 4; }
function notF(x) { if (typeof x !== "undefined") return typeof x !== "function"; return "u"; }
function mn(a, b) { return Math.min(a, b); } function mx(a, b) { return Math.max(a, b); }
function mn3(a, b, c) { return Math.min(a, b, c); }
function s(x) { return x === 0 ? (1 / x < 0 ? "-0" : "0") : String(x); }
var out = "", r;
for (r = 0; r < 300; r++) same(r & 3, r & 1), isF(r), notF(r), mn(r, 5), mx(r, 5);
for (r = 0; r < 40; r++) {
    out = "";
    for (var i = 0; i < vals.length; i++) for (var j = 0; j < vals.length; j++) out += same(vals[i], vals[j]) ? "1" : ".";
    for (i = 0; i < vals.length; i++) out += isF(vals[i]) + "" + notF(vals[i]);
}
log(out);
var nums = [0, -0, NaN, 1, -1, 1.5, -1.5, 1e300, Infinity, -Infinity, 2147483647, -2147483648];
for (r = 0; r < 60; r++) {
    out = "";
    for (i = 0; i < nums.length; i++) for (j = 0; j < nums.length; j++) out += s(mn(nums[i], nums[j])) + "," + s(mx(nums[i], nums[j])) + "," + s(mn3(nums[j], 7, nums[i])) + ";";
}
log(out);
(function () { var a = 0, b = 100; for (var i = 0; i < 1000; i++) { a = Math.max(a, i ^ 77); b = Math.min(b, i - 9); } log([a, b]); })();
/* document.all is undefined to typeof and an object otherwise: only when the shell has it */
function clamp(x) { var d = x * 0.5; return Math.max(0, Math.min(1, d)); }
for (r = 0, i = 0; i < 1000; i++) r += clamp(i / 100 - 3); log(r);
/* super.method, super getters, a parent changed later */
class A { m(x) { return x + 1; } get g() { return this.v; } static st() { return "sA"; } }
class B extends A { constructor() { super(); this.v = 5; } m(x) { return super.m(x) * 2; } get g() { return super.g + 1; } static st() { return super.st() + "B"; } n(k) { return super[k]; } miss() { return super.nothing; } }
var b = new B();
function useSuper(n) { var t = 0; for (var i = 0; i < n; i++) t += b.m(i) + b.g; return t; }
log(useSuper(500)); log(B.st()); log(typeof b.n("m")); log(b.miss());
A.prototype.m = function (x) { return -x; }; log(useSuper(500));
Object.setPrototypeOf(B.prototype, { m: function () { return 1; }, get g() { return 100; } }); log(useSuper(10));
for (i = 0; i < 300; i++) r = B.st(); log(r);
/* for-in: names added and taken away on the way, two walks at a time, inherited names, numbers */
function names(o) { var t = ""; for (var k in o) { t += k + "=" + o[k] + ";"; if (k === "del") delete o.gone; if (k === "add") o["new" + t.length] = 1; } return t; }
function pairs(a, b) { var n = 0; for (var k in a) for (var j in b) if (a[k] === b[j]) n++; return n; }
function diff(a, b) { for (var k in a) if (a[k] !== b[k]) return k; for (k in b) if (!(k in a)) return k; return null; }
for (r = 0; r < 200; r++) {
    out = names({ a: 1, b: "x", c: null }) + names({ del: 1, z: 2, gone: 3, end: 4 }) + names({ add: 1, z: 2 }).length + names(Object.create({ p: 1 }, { q: { value: 2, enumerable: true }, h: { value: 3 } })) +
          names({ 2: "t", 1: "o", x: 0 }) + names([7, 8]) + names("hi") + names(null) + pairs({ a: 1, b: 2, c: 3 }, { x: 3, y: 1 }) + diff({ a: 1, b: 2 }, { a: 1, b: 3 }) + diff({ a: 1 }, { a: 1, c: 1 }) + diff({ a: 1 }, { a: 1 });
}
log(out);
/* objects of many fields */
function Big(i) {
    this.a0 = i; this.a1 = "s" + i; this.a2 = null; this.a3 = {}; this.a4 = i * 0.5; this.a5 = 5; this.a6 = 6; this.a7 = 7; this.a8 = 8; this.a9 = 9;
    this.b0 = 0; this.b1 = 1; this.b2 = 2; this.b3 = 3; this.b4 = 4; this.b5 = 5; this.b6 = 6; this.b7 = 7; this.b8 = 8; this.b9 = 9;
    this.c0 = [i]; this.c1 = 1; this.c2 = 2; this.c3 = 3; this.c4 = 4; this.c5 = 5; this.c6 = 6;
}
var all = [], t = 0;
for (i = 0; i < 3000; i++) { var o = new Big(i); if (i % 7 === 0) all.push(o); t += o.c6 + o.a4; }
for (i = 0; i < all.length; i++) { o = all[i]; o.d0 = o.a1; o.d1 = 1; o.d2 = 2; o.d3 = 3; o.d4 = 4; o.d5 = o.c0; o.d6 = o; t += o.d5[0] + o.d0.length + Object.keys(o).length; }
log(t); log(Object.keys(all[5]).join());
delete all[5].b3; all[5].z = 1; log(Object.keys(all[5]).length + all[5].z + all[5].b4);
/* reduce with holes, a start value or none, and the array changed on the way */
var arr = [1, 2, , 4, 5];
function red(a, st) { return a.reduce(function (x, y, i, me) { return x + y * i; }, st); }
function red0(a) { return a.reduce(function (x, y) { return x + "," + y; }); }
for (i = 0; i < 300; i++) { t = red(arr, 10); out = red0(arr); }
log(t); log(out); log(red([], "none")); try { red0([]); } catch (e) { log(e.name); }
log([1, 2, 3].reduce(function (x, y, i, me) { if (i === 0) { me.push(9); me[1] = 50; } return x + y; }, 0));
