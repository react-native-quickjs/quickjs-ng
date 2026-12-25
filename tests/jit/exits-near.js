// The stubs of exits stand between pieces of code: never where a jump arrives. Generators in compiled loops, with much left and entered again.
var log = typeof console !== "undefined" ? console.log : print;
function* boxes(n) { for (var i = 0; i < n; i++) yield { v: i, s: "s" + i }; }
function* pairs(n) { for (var i = 0; i < n; i++) { yield i; if (i & 1) yield -i; } }
function sum(g) { var t = 0; for (var x of g) t += x; return t; }
var r = [];
for (var i = 0; i < 200; i++) r.push(sum(pairs(i % 30)));
log(r.slice(150).join());
var kept = []; for (var b of boxes(2000)) if (b.v % 100 === 0) kept.push(b); log(kept.map(b => b.s).join());
