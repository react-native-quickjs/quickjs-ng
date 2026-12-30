/* Calls of functions that differ each time, with fewer arguments than they declare, as many, and more; some of the functions count them. */
function assert(a, b, what) { if (a !== b) throw Error(what + ": got " + a + ", not " + b); }
const show = a => a.map(x => x === undefined ? "-" : typeof x === "object" ? "o" : String(x)).join("");
const fs = [
    function () { return show([]); },
    function (a) { return show([a]); },
    function (a, b) { return show([a, b]); },
    function (a, b, c) { b ??= "d"; return show([a, b, c]); },
    function (a, b, c, d) { d = a; return show([a, b, c, d]); },
    function (a, b, c, d, e) { return show([a, b, c, d, e]); },
    function (a, b, c, d, e, f, g) { return show([a, b, c, d, e, f, g]); },
    function (a) { return arguments.length + show([a]); },
    function (a, b, c) { "use strict"; return arguments.length + show([a, b, c, arguments[1]]); },
    function (a, ...r) { return r.length + show([a, ...r]); },
    function (a = "x", b = "y") { return show([a, b]); },
    function (a, b) { return (() => show([a, b, this === undefined ? "u" : typeof this]))(); },
    function (a, b, c) { if (a === 77777) throw Error("never"); const keep = () => [a, b, c]; b = 5; return show(keep()); },
    (a, b) => { let t = 0; for (let i = 0; i < 3; i++) t += b === undefined ? 1 : b; return "" + a + t; },
    function (a, b, c) { let s = 0; try { if (b === undefined) throw 1; s = b; } catch (e) { s = c === undefined ? -1 : -2; } return "" + s; },
];
/* the results of the interpreter's first calls are what later ones are compared with */
const calls = [f => f(), f => f(1), f => f(1, 2), f => f(1, 2, 3), f => f(1, 2, 3, 4), f => f(1, 2, 3, 4, 5), f => f(1, 2, 3, 4, 5, 6, 7, 8)];
const want = calls.map((c, n) => fs.map(f => Reflect.apply(f, undefined, [1, 2, 3, 4, 5, 6, 7, 8].slice(0, n === 6 ? 8 : n))));
assert(want[1].join(), ",1,1-,1d-,1--1,1----,1------,11,11---,01,1y,1-object,15-,13,-1", "one argument");
assert(want[3].join(), ",1,12,123,1231,123--,123----,31,31232,2123,12,12object,153,16,2", "three");
function each(k, i) {
    const f = fs[i % fs.length];
    switch (k) {
    case 0: return f();
    case 1: return f(1);
    case 2: return f(1, 2);
    case 3: return f(1, 2, 3);
    case 4: return f(1, 2, 3, 4);
    case 5: return f(1, 2, 3, 4, 5);
    default: return f(1, 2, 3, 4, 5, 6, 7, 8);
    }
}
for (let i = 0; i < 60000; i++) {
    const k = i % 7;
    assert(each(k, i), want[k][i % fs.length], "call " + k + " of " + i % fs.length);
}
/* a value from an earlier call, left where the arguments go, is not taken for one */
const o = {}, two = [(a, b, c, d) => d, (a, b, c, d) => c, (a, b, c, d) => b, (a, b) => b, (a, b, c) => b === undefined && c === undefined ? undefined : 1];
function mixed(i) { fs[6](o, o, o, o, o, o); return two[i % 5](i); }
for (let i = 0; i < 20000; i++) assert(mixed(i), undefined, "left behind");
/* the new object of a call that takes its arguments from the window lives as long as the function looks at it */
const objs = [function () { let s = 0; for (let i = 0; i < arguments.length; i++) { const t = { x: arguments[i].x }; s += t.x; } return s; },
    function (a) { const l = []; for (let i = 0; i < 4; i++) l.push([i]); return a.x + arguments[1].x + arguments[2].x; },
    function (a, ...r) { return a.x + r[0].x + r[1].x; }, (a, b, c) => a.x + b.x + c.x, function (a, b) { return a.x + b.x + arguments[2].x; }];
function young(i) { return objs[i % 5]({ x: i }, { x: 1 }, { x: 2 }); }
for (let i = 0; i < 40000; i++) assert(young(i), i + 3, "arguments that nobody else holds");
/* and one that throws leaves everything as it was */
const thrower = [function () { if (arguments.length === 2) throw arguments[1]; return 0; }, a => a, a => a, (a, b, c) => c, (a, b, c) => c, a => a];
let caught = 0;
function guarded(i) { try { return thrower[i % 6](i, "t"); } catch (e) { caught += e === "t"; return -1; } }
for (let i = 0; i < 12000; i++) assert(guarded(i), i % 6 === 0 ? -1 : i % 6 === 3 || i % 6 === 4 ? undefined : i, "guarded");
assert(caught, 2000, "caught");
