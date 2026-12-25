function math(n, a) {
  var s = 0;
  for (var i = 0; i < n; i++) {
    var x = a[i & 255];
    s += Math.floor(x) + Math.sqrt(x) + Math.abs(x - 50) + Math.max(x, 3) + Math.min(x, 97);
  }
  return s;
}
function V(x, y) { this.x = x; this.y = y; }
function add(a, b) { return a + b; }
function calls(n) {
  var a = new V(1.5, 2.5), b = new V(0.5, 1.25), s = 0;
  for (var i = 0; i < n; i++) { s = add(s, a.x * b.x + a.y * b.y); }
  return s;
}
var a = [];
for (var k = 0; k < 256; k++) a.push(k * 0.37 + 0.11);
print(math(400000, a));
print(calls(2000000));
function Inner() {}
Inner.p = 5;
Inner.q = 7;
function Outer() {}
Outer.p = Inner;
function chain(o) { return o.p.q; }
var cs = 0;
for (var w = 0; w < 2000; w++) cs += chain(Outer);
print(cs);
