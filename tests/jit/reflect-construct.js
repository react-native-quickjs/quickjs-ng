/* Reflect.construct of compiled functions, as the super call of a class turned into functions makes it. */
function check(c, m) { if (!c) throw Error(m); }
function A(x, y) { if (!(this instanceof A)) throw TypeError("no"); this.x = x; this.y = y; this.n = arguments.length; if (x === -7) throw RangeError("seven"); if (x === -8) return [x]; if (x === -9) return 5; }
A.prototype.sum = function () { return this.x + (this.y === undefined ? 0.5 : this.y); };
function sup(D) { return function () { var S = Object.getPrototypeOf(D); var N = Object.getPrototypeOf(this).constructor; return Reflect.construct(S, arguments, N); }; }
function B() { var _this = Bsup.apply(this, arguments); _this.b = 1; return _this; }
Object.setPrototypeOf(B, A); B.prototype = Object.create(A.prototype, { constructor: { value: B, writable: true, configurable: true } });
B.prototype.twice = function () { return this.sum() * 2; };
var Bsup = sup(B);
class K { constructor(a) { this.a = a; this.t = new.target; } }
class L extends K { constructor(a) { super(a); this.l = 1; } }
function mk(a) { return Reflect.construct(A, a); }
function mk2(f, a, t) { return Reflect.construct(f, a, t); }
var keep = [], s = 0;
for (var i = 0; i < 5000; i++) {
    var o = { i: i }, b = new B(i, 2), c = new B(i), d = new B(o, "z");
    check(b.twice() === 2 * i + 4 && c.twice() === 2 * i + 1 && b.n === 2 && c.n === 1 && b.b === 1, "derived");
    check(b instanceof B && b instanceof A && d.x === o && d.y === "z", "chain");
    if (i % 50 === 0) keep.push(d);
    check(mk([i, 1, 2]).n === 3 && mk([]).n === 0 && mk([-8])[0] === -8 && mk([-9]).x === -9, "plain");
    var hole = [1, , 3]; check(mk(hole).y === undefined && mk(hole).n === 3, "hole");
    check(mk({ length: 2, 0: i, 1: 4 }).sum() === i + 4, "array-like");
    check(mk2(K, [i], K).t === K && mk2(K, [i], L).t === L && mk2(L, [i], L).l === 1 && mk2(K, [i], A) instanceof A, "class");
    check(mk2(Array, [3], A).length === 3 && mk2(Date, [0], Date).getTime() === 0, "native");
}
for (i = 0; i < 300; i++) {
    var e = null;
    try { new B(-7); } catch (x) { e = x; }
    check(e instanceof RangeError, "throws");
    e = null; try { mk2(A, [1], Math.abs); } catch (x) { e = x; } check(e instanceof TypeError, "not a constructor");
    e = null; try { mk(1); } catch (x) { e = x; } check(e instanceof TypeError, "no list");
}
keep.forEach(function (k, j) { check(k.x.i === j * 50 && k.sum() === "[object Object]z", "kept"); });
(function () { var a = [1, 2]; a.length = 1; check(mk(a).n === 1, "short"); })();
print("ok");
