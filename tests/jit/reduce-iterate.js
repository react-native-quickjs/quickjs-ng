// reduce and reduceRight without a first value, loops over Map and Set that change them, and for-in over objects given another prototype.
var log = typeof console !== "undefined" ? console.log : print, out = [];
function sum(a) { return a.reduce((p, v) => p + v); }
function back(a) { return a.reduceRight((p, v, i) => p + "," + v + i); }
function both(a) { return a.reduce((p, v, i, b) => p + v * i + b.length, 0) + a.reduceRight((p, v) => p - v, 1); }
var arrays = [[1, 2, 3], [5], ["a", "b", 3], [1.5, 2.5], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9]];
for (var q = 0; q < 300; q++) for (var a of arrays) out[q % 50] = sum(a) + "|" + back(a) + "|" + both(a);
var holes = [, 1, , 2, ,]; out.push(sum(holes), back(holes), both(holes));
for (var bad of [[], [, ,]]) for (var f of [sum, back]) try { out.push(f(bad)); } catch (e) { out.push(e.name); }
out.push(sum(arrays[0]), back(arrays[4]), sum({ __proto__: Array.prototype, length: 2, 0: "x", 1: "y" }));
var shrink = [1, 2, 3, 4, 5]; out.push(shrink.reduce((p, v, i, b) => { if (i === 2) b.length = 3; return p + v; }));
function vals(s) { var r = 0; for (var v of s) r = r * 3 + v | 0; return r; }
function keys(m) { var r = 0; for (var v of m.keys()) { if (v === 3) continue; r = r * 5 + v | 0; if (v > 90) break; } for (var v of m.values()) r += v; return r; }
function pairs(m) { var r = 0; for (var [k, v] of m) r += k * v; return r; }
function change(s) { var r = []; for (var v of s) { r.push(v); if (v < 5) { s.delete(v); s.add(v + 10); } if (v === 12) s.clear(); } return r.join(); }
var S = new Set, M = new Map; for (var i = 0; i < 100; i++) { S.add(i); M.set(i, i * 2); }
for (var q = 0; q < 300; q++) out[q % 40] += vals(S) + keys(M) + pairs(M) + change(new Set([1, 2, 3, 7]));
out.push(vals(new Set(["1", 2])), vals([3, 4]), keys(new Map([[1, 1]])), vals(new Set));
function names(o) { var s = ""; for (var k in o) s += k + o[k]; return s; }
class P { m() {} } function E5() { this.x = 1; } E5.prototype.m = 3;
for (var q = 0; q < 200; q++) {
    var o = { a: 1, b: 2 }; o.__proto__ = { __proto__: {} }; var p = { a: 1 }; p.__proto__ = { z: 9 };
    out[q % 30] += names(o) + names(p) + names(new P) + names(new E5) + names(Object.create({ __proto__: null, y: 1 }));
    o.c = 3; out[q % 30] += names(o); delete o.a; o.d = 4; out[q % 30] += names(o); for (var k in o) { delete o.d; o[k + "n"] = 1; out[q % 30] += k; }
}
log(out.join("\n"));
