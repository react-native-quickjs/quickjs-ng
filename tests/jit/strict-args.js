"use strict";
/* `arguments` of strict functions whose parameters are never assigned is not made when only its length and elements are asked for: what is read is
   what was passed, and everything else behaves like the strict object. `instanceof` with classes that are derived from others. */
function check(c, m) { if (!c) throw Error(m); }
function a1(x, y) { return arguments.length > 2 && arguments[2] !== undefined ? arguments[2] : x; }
function a2() { var s = 0; for (var i = 0; i < arguments.length; i++) s += arguments[i]; return s; }
function a3(x) { x = 5; return arguments[0]; }                          /* not tied to the parameter */
function a4(x) { var f = function () { x = 9; }; f(); return arguments[0] * 100 + x; }
function a5(x) { arguments[0] = 7; return x * 10 + arguments[0]; }
function a6(k) { return arguments[k]; }
function t(a, b, c) { return this.k + a + b + (c === undefined ? 100 : c); }
function a7() { return t.apply(this, arguments); }
function a8(x, y) { return t.apply(this, arguments); }
function a9(x) { x++; return t.apply(this, arguments); }
function a10() { var a = arguments; return a.length + a[0]; }
function a11() { return a6(1, arguments)[0]; }
function a12() { return (function () { return arguments.length; })() + arguments.length; }
function a13(x) { return typeof arguments[-1] + typeof arguments["nope"] + arguments["length"] + typeof arguments[x]; }
function b1(x = 3) { return arguments[0] === undefined ? x : arguments[0]; }
var o = { k: 1000, a7: a7, a8: a8, a9: a9 };
class A { }
class B extends A { }
class C extends B { }
class H extends B { static [Symbol.hasInstance](v) { return v === 1; } }
class I extends H { }
function F() { }
function inst(v, K) { return v instanceof K; }
var vs = [new A, new B, new C, new F, 1, null, {}, new I], ks = [A, B, C, F, H, I, Object, Function];
for (var i = 0; i < 4000; i++) {
    check(a1(i) === i && a1(i, 2) === i && a1(i, 2, 3) === 3 && a1(i, 2, undefined) === i, "a1");
    check(a2() === 0 && a2(1, 2, i) === 3 + i, "a2");
    check(a3(i) === i, "a3");
    check(a4(2) === 209, "a4");
    check(a5(3) === 37, "a5");
    check(a6(0) === 0 && a6(1, i) === i && a6(2, 3) === undefined && a6("length", 1) === 2, "a6");
    check(o.a7(i, 1) === 1101 + i && o.a7(i, 1, 2) === 1003 + i && o.a8(i, 1, 2) === 1003 + i && o.a9(i, 1, 2) === 1003 + i, "apply");
    check(a10(i, 0) === 2 + i && a11(4) === 4 && a12(1, 2) === 2, "alias");
    check(a13(0) === "undefinedundefined1number", "a13");
    check(b1() === 3 && b1(4) === 4, "default");
    if (i % 100 === 0) {
        var r = "";
        for (var v of vs) for (var k of ks) r += inst(v, k) ? 1 : 0;
        check(r === "1000001011000010111000100001001000001100000000000000001011000010", "instanceof " + r);
    }
}
var threw = 0;
try { a6("callee"); } catch (e) { threw = e instanceof TypeError; }
check(threw === true, "callee");
(function () { try { (function (x) { return arguments["callee"]; })(1); threw = 0; } catch (e) { threw++; } })();
check(threw === 2, "callee throws");
var ap = Function.prototype.apply;
Function.prototype.apply = function (a, b) { return Object.prototype.toString.call(b) + b.length; };
check(o.a7(1, 2) === "[object Arguments]2", "apply replaced " + o.a7(1, 2));
Function.prototype.apply = ap;
check(o.a7(1, 2) === 1103, "apply back");
print("ok");
