function pt(x) { return { x: x, y: [x] }; }
function outer(x) { return pt(x); }
function other(x) { if (x < 0) return { p: x, q: 2, r: 3 }; return pt(x); }
function second(x) { var o = { p: x, q: 2, r: 3 }; return o.p < 0 ? o : pt(x); }
function work(n) { var s = 0; for (var i = 0; i < n; i++) s = (s * 31 + i) | 0; return s; }
var src = []; for (var i = 0; i < 40; i++) src.push(i);
var out, s = 0;
for (var r = 0; r < 60; r++) { out = [src.map(outer), src.map(other), src.map(second), src.map(pt)]; s ^= work(20000); }
for (var a of out) print(JSON.stringify(a[7]), Object.keys(a[9]).join(), a.length);
print(s);
