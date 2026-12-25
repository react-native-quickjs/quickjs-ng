// `arguments` of sloppy functions that name no parameter: its elements are its own, and it has `callee`. lodash is full of these.
// Evaluated, because a module has no sloppy functions.
(0, eval)(`
function check(c, m) { if (!c) throw Error(m); }
function rest(f, start) {
    return function () {
        for (var args = arguments, i = -1, n = Math.max(args.length - start, 0), a = Array(n); ++i < n;)
            a[i] = args[start + i];
        i = -1;
        for (var o = Array(start + 1); ++i < start;)
            o[i] = args[i];
        o[start] = a;
        return f.apply(this, o);
    };
}
function hybrid(f, g) {
    function w() {
        for (var n = arguments.length, a = Array(n), i = n; i--;)
            a[i] = arguments[i];
        return (this && this !== globalThis && this instanceof w ? g : f).apply(this, a);
    }
    return w;
}
function self() { return arguments.callee; }
function fact() { var a = arguments, n = a[0]; return n < 2 ? 1 : n * a.callee(n - 1); }
function kind() { return Object.prototype.toString.call(arguments) + Object.getOwnPropertyNames(arguments).join() + typeof arguments[Symbol.iterator]; }
function write() { var a = arguments; a[0] = 5; a.length = 1; a.callee = 7; return a[0] * 100 + a.length * 10 + a.callee; }
function keep() { return arguments; }
function spread() { return [...arguments].join("-"); }
function leave() { var a = arguments, o = a[0]; return o.x + a.length + (a.callee === leave ? 0 : 1000); }
function mapped(x) { arguments[0] = 9; return x * 10 + arguments[0] + (arguments.callee === mapped ? 0 : 1000); }
function* gen() { yield arguments.length; yield arguments[0]; yield arguments.callee === gen; }
function inl(i) { return self(i) === self && fact(5) === 120 && leave({ x: i }, 1) === i + 2; }

var r = rest(function (a, b) { return this.k + a + b.length + (b[0] || 0); }, 1), o = { k: 1, r: r };
var h = hybrid(function (a, b) { return a + b; }, function (a, b) { this.s = a * b; });
for (var i = 0; i < 6000; i++) {
    check(o.r(i, 2, 3) === i + 5 && o.r(i) === i + 1 && Number.isNaN(o.r()), "rest");
    check(h(i, 1) === i + 1 && new h(i, 2).s === 2 * i, "hybrid");
    check(self() === self && self(1, 2) === self, "callee");
    check(fact(6) === 720, "fact");
    check(write(1, 2) === 517, "write");
    check(spread() === "" && spread(i, 2) === i + "-2", "spread");
    check(leave({ x: i }) === i + 1, "leave");
    check(mapped(1) === 99 && Number.isNaN(mapped()), "mapped");
    check(inl(i), "inline");
    var a = keep(i, "s", o);
    check(a.length === 3 && a[0] === i && a[2] === o && a[3] === undefined && a.callee === keep, "keep");
    if (i % 50 === 0) {
        check(kind(1, 2) === "[object Arguments]0,1,length,calleefunction", "kind " + kind(1, 2));
        check([...gen(4, 5)].join() === "2,4,true", "gen");
        check(leave({ y: 1, x: i }, 3) === i + 2, "other shape");
        try { leave(); check(false, "no error"); } catch (e) { check(e instanceof TypeError, "error"); }
    }
}
print("ok");
`);
