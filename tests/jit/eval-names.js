// functions made by a direct eval: names they look up outside, before and after an eval declares a variable of that name
var p = typeof print === "function" ? print : console.log, out = [], g1 = 10;
globalThis.g1 = 10; globalThis.gf = function (x) { return [this === undefined || this === globalThis, x]; };
function gen(text) { return function (object) { var q; return [eval("(" + text + ")"), function (s) { return eval(s); }, function (s) { eval(s); }]; }; }
var a = gen("function (n) { var s = 0; for (var i = 0; i < n; i++) s += g1 + Math.max(i, 2) + object.k; return s + Object.keys(object).join(); }")({ k: 1, l: 2 });
var b = gen("function (x) { return gf(x); }")({}), c = gen("function (x) { var r = x; try { r = nothere; } catch (e) { return r + e.name; } return r; }")({});
var d = gen("function (x) { try { return typeof late + late; } catch (e) { return e.name + x; } }")({});
function T(f) { try { var r = f(); return typeof r === "object" ? r.join("/") : r; } catch (e) { return e.name; } }
function run(n) { for (var i = 0; i < n; i++) { var t = [T(() => a[0](5)), T(() => b[0](i & 3)), T(() => c[0](i & 1)), T(() => d[0](i & 1))]; if (i < 2 || i === n - 1) out.push(t.join(" ")); } }
run(300);
(function () { "use strict"; for (var i = 0; i < 300; i++) if (T(() => b[0](1)) !== "true/1") throw Error("strict"); })();
// each function has a variable object of its own; q and object are plain variables of it
var x = (function () { var f = eval("(function (n) { var s = 0; for (var i = 0; i < n; i++) s += g1; return s + typeof fresh + (typeof fresh === 'function' ? fresh(n) : '') + gf(1); })");
    return [f, function (s) { return eval(s); }, eval]; })();
for (var i = 0; i < 300; i++) x[0](4);
out.push(x[0](4));
function own(late) { var f = eval("(function (n) { var s = 0; for (var i = 0; i < n; i++) s += g1; return s + typeof fresh + (typeof fresh === 'function' ? fresh(n) : '') + gf(1); })"), i, r = [];
    for (i = 0; i < 200; i++) { f(3); if (i === 100) r.push(f(3)); if (i === 120) { eval("var g1 = 7"); r.push(f(3)); } if (i === 150) { eval("function fresh(z) { return z * 2 + (this === undefined || this === globalThis ? 'u' : 'o'); }"); r.push(f(3)); }
        if (i === 170) { eval("var gf = (x) => 'own' + x"); r.push(f(3)); } if (i === 180) { r.push(eval("delete g1"), f(3)); } if (i === 190) { eval("var g1 = undefined"); r.push(f(3)); } }
    return r.join(" "); }
for (i = 0; i < 6; i++) out.push(own(i));
// a variable that is `with`ed as well
function w(o) { with (o) { return eval("(function () { return typeof kk + g1; })"); } }
var w1 = w({ kk: 1 }), w2 = w({ g1: 5 }); for (i = 0; i < 200; i++) { w1(); w2(); } out.push(w1() + w2());
p(out.join("\n"));
