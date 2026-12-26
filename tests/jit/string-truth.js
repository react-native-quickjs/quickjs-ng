// strings of every kind as conditions
function t(v) { return v ? 1 : 0; }
function u(v) { return !v; }
function w(v, x) { while (v) { x++; v = ""; } return x; }
var a = ["", "a", "ab\u4e00", "\u4e00".slice(1), "x".repeat(400) + String(Math.random()), 0, 1, -0, NaN, 0.5, null, undefined, {}, [], 0n, 5n, 1n << 80n, true, false, Symbol(), t], s = 0;
var want = [0, 1, 1, 0, 1, 0, 1, 0, 0, 1, 0, 0, 1, 1, 0, 1, 1, 1, 0, 1, 1];
for (var i = 0; i < 40000; i++) { var k = i < 9000 ? 5 + i % 14 : i % a.length; if (t(a[k]) !== want[k] || u(a[k]) !== !want[k] || w(a[k], 3) !== 3 + want[k]) throw Error("truth " + k); }
print("ok");
