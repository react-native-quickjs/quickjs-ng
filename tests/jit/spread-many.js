// Calls and constructions with a spread: the list may change in the call, be long, or not be a plain array.
var out = [];
function sum() { var r = 0; for (var i = 0; i < arguments.length; i++) r += arguments[i]; return r; }
function Sum() { var r = 0; for (var i = 0; i < arguments.length; i++) r += arguments[i]; this.sum = r; this.target = new.target === Sum; }
class Base { constructor(...x) { this.n = x.length; this.last = x[x.length - 1]; } }
class Derived extends Base { constructor(...x) { super(...x, 7); this.d = x[0]; } }
function upto(n) { var a = []; for (var i = 0; i < n; i++) a.push(i); return a; }
function empties(list, first) { list.length = 0; list.push({}, {}); return first.v + arguments.length + arguments[arguments.length - 1].v; }
function call(a) { return sum(...a); }
function make(a) { return new Sum(...a); }
function derive(a) { return new Derived(...a); }
function lists(a, b) { return [...a, 1, 2, ...b, 3, ...a]; }
function change(n) { var a = []; a.push(a); for (var i = 0; i < n; i++) a.push({ v: i }); return empties(...a); }
function twice(a) { var x = [...a], y = sum(...a); x.push(y); return x.length + y; }
for (var round = 0; round < 60; round++) {
    var r = [];
    for (var n of [0, 1, 4, 8, 9, 31, 32, 33, 100, 512, 513, 700]) {
        var a = upto(n), s = make(a), d = derive(a);
        r.push(call(a), s.sum, s.target, s instanceof Sum, d.n, d.last, d.d, twice(a), lists(a, a).length, lists(a, "xyz").join().length);
        if (n > 1)
            r.push(change(n));
    }
    r = r.join();
    if (out[out.length - 1] !== r)
        out.push(r);
}
print(out.length, out[0]);
// not plain arrays, after the code was made for those
var holes = [1, , 3], own = [1, 2, 3], log = [];
own[Symbol.iterator] = function* () { log.push("own"); yield 5; yield 6; };
class Sub extends Array {}
for (var x of [holes, own, Sub.from([1, 2]), new Set([1, 2, 3]), "ab", (function () { return arguments; })(4, 5), new Uint8Array([1, 2])])
    print(String(call(x)), String(make(x).sum), derive(x).n, lists(x, x).length);
print(log.length);
for (var bad of [null, undefined, 1, {}])
    for (var f of [call, make, derive, function (x) { return lists([], x); }])
        try { f(bad); print("no error"); } catch (e) { print(e instanceof TypeError); }
try { new (() => 1)(...[1, 2]); } catch (e) { print(e instanceof TypeError); }
try { Base(...upto(40)); } catch (e) { print(e instanceof TypeError); }
Array.prototype[Symbol.iterator] = function* () { yield 40; yield 2; };
print(call([1, 2, 3]), make([1]).sum, derive([1]).n, lists([1], [2]).join());
class Target { constructor(a) { this.t = new.target; } }
class Under extends Target { constructor(...a) { super(...a); } }
for (var i = 0; i < 400; i++) { var u = Reflect.construct(Target, [i], Under), w = new Target(...[i]), z = new Under(...upto(20)); }
print(u.t === Under, w.t === Target, z.t === Under);
