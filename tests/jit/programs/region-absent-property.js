(function () {
  for (i = 0; i < 200; i++) {
  }
})();
function Six(i) {
  this.g = 6; this.h = 7; this.i = 8; this.j = 9; this.k = 10; this.l = 11;
}
(function () {
  var s = 0, i, o;
  for (i = 0; i < 100; i++) {
    o = new Six(i);
    s += o.a + o.l + o.r;
  }
})();
print("the loops ended");
function Big(i) { this.g = 6; this.h = 7; this.i = 8; this.j = 9; this.k = 10; this.l = i; }
function f(n) { var s = 0, i, o; for (i = 0; i < n; i++) { o = new Big(i); s += o.l + (o.a === undefined ? 1 : 0); } return s; }
print(f(100), f(3000));
class P { constructor(x, y) { this.x = x; this.y = y; } }
function g(n) { var s = 0; for (var i = 0; i < n; i++) { var p = new P(i, 1); s += p.x + p.y; if (p.z !== undefined) s += p.z; } return s; }
print(g(3000));
var kept = [];
Object.defineProperty(P.prototype, "z", { get() { kept.push(this); return 1; }, configurable: true });
print(g(300), kept.length, kept.every((p, i) => p.x === i && p.y === 1));
delete P.prototype.z; P.prototype.z = 2; print(g(300));
class Q { constructor(x) { this.x = x; } get twice() { all.push(this); return this.x * 2; } }
var all = [];
function h(n) { var s = 0; for (var i = 0; i < n; i++) { var q = new Q(i); s += q.twice + q.x; } return s; }
print(h(200), all.length, all.every((q, i) => q.x === i));
