// strict equality where one side is an integer the compiler knows or not, and the other may be anything
var p = typeof print === "function" ? print : console.log;
var vals = [0, 1, 5, -1, 5.5, 5.0, -0, NaN, "5", "", null, undefined, true, false, {}, [], Symbol.iterator, 5n, 2147483647, 2147483648, "x".repeat(70) + 1], max = 5, big = 2147483648, h = 0;
function find(a, v) { for (var i = 0; i < a.length; i++) if (a[i] === v) return i; return -1; }
function count(a) { var n = 0; for (var i = 0; i < a.length; i++) { if (a[i] === max) n++; if (max === a[i]) n += 100; if (a[i] !== max) n += 10000; if (a[i] === i) n += 1000000; } return n; }
function flags(a, k) { var r = []; k |= 0; for (var i = 0; i < a.length; i++) r.push(a[i] === k, k !== a[i], a[i] === (k + 0.5), a[i] === big); return r.map(Number).join(""); }
var f = (v) => v === max, r;
function callback(a) { for (var i = 0; i < a.length; i++) { var v = a[i]; if (f(v, i, a)) return i; } return -1; }
for (var t = 0; t < 500; t++) { r = [find(vals, vals[t % vals.length]), count(vals), flags(vals, t % 7 - 1), callback(vals), callback(vals.slice(t % 9))]; h = (h * 31 + r.join().split("").reduce((a, c) => a * 7 + c.charCodeAt(0) | 0, 0)) | 0; }
p(h); p(r.join(" ")); max = 5.5; p(count(vals), callback(vals)); max = "5"; p(count(vals), callback(vals));
