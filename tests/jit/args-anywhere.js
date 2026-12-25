"use strict";
// What the call passed is read in the middle of functions that have code of their own, before and after that code is left, with more and fewer
// arguments than are declared.
function check(c, m) { if (!c) throw Error(m); }
function sum(a, b) {
    var o = a.v + 1, s = 0;
    for (var i = 0; i < arguments.length; i++) s += i === 0 ? o : arguments[i];
    return s * 10 + arguments.length + (b === undefined ? 0.5 : 0);
}
function late(o) { var v = o.x; return v + arguments.length * 100 + (arguments.length > 1 ? arguments[arguments.length - 1] : 0); }
function both(o) { var n = arguments.length; o.x; for (var i = n; i--;) if (arguments[i] === 7) return i; return -n; }
function tail(o, ...r) { return o.x + r.length * 100 + (r.length ? r[r.length - 1] : 0); }
function mid(o) { var x = o.x, a = arguments; return x + a.length * 100 + (a[1] || 0); }
function add(a, b, c) { return this.k + a + (b | 0) * 2 + (c | 0) * 3 + arguments.length * 1000; }
function fwd() { return add.apply(this, arguments); }
function fwd2(a) { var t = this.k; return t + add.apply(this, arguments); }
function fwdf(f) { return f.apply(this, arguments); }
function past(i) { return arguments[i]; }
function deep(n) { return arguments.length === 3 && arguments[2] === "z" ? deep(n + 1, n, "z") : "lost " + arguments.length; }
function deepr(n, ...r) { return r.length === 2 && r[1] === "z" ? deepr(n + 1, n, "z") + 1 : NaN; }
function Made() { var o = this; o.n = arguments.length; o.l = arguments[o.n - 1]; }
// These ask only which function they are, or where its super starts: other code calls them directly.
var named = function me(o, n) { return n > 0 ? me(o, n - 1) + 1 : o.x + (me === named ? 0 : 1000); };
function outer(o, p, q, r, s) { var t = named(o, 2); return t + arguments.length * 10; }
var base = { up(o) { return o.x; } }, sub = { __proto__: base, up(o) { return super.up(o) + o.x; } };
function outer2(o) { return sub.up(o) + arguments.length * 10; }
var o = { k: 5, fwd, fwd2 }, x = { x: 1 };
for (var i = 0; i < 6000; i++) {
    check(sum({ v: i }) === (i + 1) * 10 + 1.5, "sum 1");
    check(sum({ v: i }, 2, 3) === (i + 6) * 10 + 3, "sum 3");
    check(late(x, i) === 201 + i && late(x) === 101, "late");
    check(both(x, 1, 7, 2) === 2 && both(x, 1) === -2 && both(x, 7) === 1, "both");
    check(tail(x) === 1 && tail(x, 4, i) === 201 + i, "tail");
    check(mid(x) === 101 && mid(x, i, 9) === 301 + i, "mid");
    check(o.fwd(1, 2, 3) === 3019 && o.fwd(i) === 1005 + i && o.fwd2(i, 1, 1, 1) === 4015 + i, "apply");
    check(past(1, i) === i && past(0) === 0, "past");
    check(new Made(1, i).l === i && new Made(i).n === 1, "made");
    check(outer(x, 1, 2, 3) === 43 && outer2(x, 1) === 22, "direct");
    if (i % 40 === 0) {
        var y = { y: 1, x: i + 0.5 }, z = { z: 1, y: 1, x: "s" };
        check(late(y, 1) === i + 201.5 && late(z, 1, 2) === "s3002", "late exit");
        check(outer(y) === i + 12.5 && outer2(y, 1, 2) === 2 * i + 31 && outer2(z) === "ss10", "direct exit");
        check(tail(y, 1) === i + 101.5 && tail(z) === "s00", "tail exit");
        check(mid(y, 1, 2, 3) === i + 401.5 && mid(z) === "s1000", "mid exit");
        check(sum({ w: 1, v: 0.5 }, "a", 2) === "1.5a203" || Number.isNaN(sum({ w: 1, v: 0.5 }, "a", 2)), "sum exit");
        check(past(3, 1) === undefined && past(-1) === undefined && past("length", 1, 2) === 3, "past the end");
        check(o.fwd(0.5, 1) === 2007.5 && o.fwd.call({ z: 0, k: 1 }, 1) === 1002, "apply exit");
        try { late(null, 1, 2); check(false, "no error"); } catch (e) { check(e instanceof TypeError, "error"); }
        try { fwdf(1); check(false, "no error"); } catch (e) { check(e instanceof TypeError, "error 2"); }
        var g = function () { return arguments.length; };
        check(fwdf(g, 1, 2) === 3, "fwdf");
        g.apply = function (t, a) { return a.length * 10 + a[1]; };
        check(fwdf(g, 4, 2) === 34, "own apply");
    }
}
for (i = 0; i < 6; i++) {
    try { check(false, deep(0, 0, "z")); } catch (e) { check(e instanceof RangeError || e instanceof InternalError, "deep " + e); }
    try { check(false, deepr(0, 0, "z")); } catch (e) { check(e instanceof RangeError || e instanceof InternalError, "deepr " + e); }
}
print("ok");
