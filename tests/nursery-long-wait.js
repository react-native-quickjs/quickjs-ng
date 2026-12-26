// Objects that replace older ones in a large array, then in a small one, then trees that stay: how long the nursery is left to fill must not show.
var log = typeof print === "function" ? print : console.log;
class P { constructor(i) { this.x = i; this.next = null; } } function fill(a, n) { for (var i = 0; i < n; i++) { var p = new P(i); p.next = a[i % a.length]; if (p.next) p.next.next = null; a[i % a.length] = p; } }
function total(a) { var s = 0; for (var p of a) for (; p; p = p.next) s += p.x; return s; } function tree(d) { return d ? { l: tree(d - 1), r: tree(d - 1), v: d } : null; } function count(t) { return t ? 1 + count(t.l) + count(t.r) : 0; }
var big = new Array(12000).fill(null), small = new Array(50).fill(null), keep = [];
for (var k = 0; k < 6; k++) { fill(big, 300000); fill(small, 100000); keep.push(tree(12)); if (k % 2) keep.shift(); log(total(big), total(small), keep.map(count).join()); }
