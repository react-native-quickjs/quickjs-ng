// for-of over generators that go on in compiled code: how they end, and what the loop does then.
var log = typeof console !== "undefined" ? console.log : print;
function* count(n) { for (var i = 0; i < n; i++) yield i; return "unseen"; }
function* boxes(n) { for (var i = 0; i < n; i++) yield { v: i, s: "s" + i }; }
function* breaks(n, at) { try { for (var i = 0; i < n; i++) { if (i === at) throw new Error("at " + i); yield i; } } finally { ended++; } }
function* star(n) { for (var i = 0; i < n; i++) { yield i; if (i % 3 === 0) yield* count(2); if (i % 5 === 0) yield* [7, 8]; if (i % 7 === 0) yield* odd(i); } }
function odd(k) { return { [Symbol.iterator]() { var n = 0; return { next() { return { get done() { reads++; return n++ > 1; }, get value() { reads++; if (k === bad) throw new TypeError("value " + k); return k; } }; } }; } }; }
function* nested(d) { if (d > 0) for (var x of nested(d - 1)) yield x + 1; yield d; }
function* sent() { var r = []; for (var i = 0; i < 4; i++) r.push(yield i); return r.join(); }
var ended = 0, reads = 0, bad = -1;

function sum(g) { var t = 0; for (var x of g) t += x; return t; }
function sumBox(g) { var t = 0, k = 0; for (var x of g) { t += x.v; k += x.s.length; } return t + ":" + k; }
function until(g, m) { for (var x of g) if (x === m) return x; return -1; }
function safe(f) { try { return f(); } catch (e) { return e.name + " " + e.message; } }
function spread(g) { return [...g].join(""); }
function twice(g) { var t = 0; for (var x of g) { t += x; if (x === 2) for (var y of g) t += 100 * y; } return t; }

var r;
for (var i = 0; i < 300; i++) {
    r = [sum(count(40)), sumBox(boxes(30)), sum(star(9)), sum(nested(6)), until(breaks(20, 99), 9), safe(() => sum(breaks(20, 11))), spread(count(5)), twice(count(6)), ended, reads];
    if (i % 100 === 0) log(r.join(" "));
}
bad = 7; log(safe(() => sum(star(9))), reads); bad = -1;
var g = count(10); log(until(g, 3), sum(g), g.next().done);
g = sent(); g.next(); for (i = 1; i < 4; i++) g.next("s" + i); log(JSON.stringify(g.next("last")));
var self = (function* () { for (var i = 0; i < 50; i++) yield i > 40 ? safe(() => sum(self)).slice(0, 9) : 1; })(), out = []; for (var x of self) out.push(x); log(out.slice(39).join());
var P = Object.getPrototypeOf(Object.getPrototypeOf(count(1))), next = P.next, seen = 0;
P.next = function (v) { seen++; return next.call(this, v); }; log(sum(count(40)), seen); P.next = next; log(sum(count(40)), seen);
g = count(5); g.next = () => ({ done: true }); log(sum(g));
var kept = []; for (var b of boxes(2000)) if (b.v % 100 === 0) kept.push(b); log(kept.map(b => b.s).join());
