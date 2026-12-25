function A(x) { this.x = x; } A.prototype.get = function () { return this.x; };
function B(x) { this.y = 1; this.x = x; } B.prototype.get = function () { return this.x * 2; };
function f(v) { var o = { v: v, w: 1 }; var r = o.v.get(); o.w = r; return o.v.x + o.w; }
function g(v) { var o = { v: v }; return o.v.zz; }
function h(v) { var o = { v: v, k: 2 }; var t = o.v.x; if (t > 5) o.k = t; return o.v.x + o.k + o.v.x; }
var s = 0, l = [new A(1), new B(2), new A(3), { x: 9, get: function () { return 4; } }, { get x() { return 6; }, get: function () { return 7; } }, { q: 1, w: 2, x: 7, get() { return 8; } }];
for (var i = 0; i < 200; i++) { s += f(l[i % (i < 60 ? 1 : i < 120 ? 2 : 6)]) + h(l[i % (i < 60 ? 1 : i < 120 ? 2 : 6)]); s += g(l[i % 6]) === undefined ? 1 : 0; }
print(s);
function k(v) { var o = { v: v }; return o.v.length; }
for (var i = 0; i < 100; i++) s += k(i < 40 ? "abc" : i < 60 ? [1, 2] : i < 80 ? { length: 5 } : 7) || 0;
print(s);
try { f(null); } catch (e) { print(e.message); } try { h(undefined); } catch (e) { print(e.message); } try { g(null); } catch (e) { print(e.message); }
function g2(v) { var o = { v: v }; return o.v.zz; }
s = 0; for (var i = 0; i < 60; i++) s += g2(i % 2 ? new A(1) : { q: 1 }) === undefined ? 1 : 0; print(s);
function h3(v) { var o = { v: v }; return o.v.x; }
s = 0; for (var i = 0; i < 60; i++) s += h3(i % 3 ? i % 2 ? { x: 1 } : { q: 1, x: 2 } : { get x() { return 4; } }); print(s);
