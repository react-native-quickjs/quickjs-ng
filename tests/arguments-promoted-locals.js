// A function with parameters and an `arguments` binding keeps its locals in registers; the parameters stay in the frame, where the
// arguments object of sloppy code aliases them. Locals beside every form of `arguments` (length, element reads, the whole object,
// apply forwarding), parameter writes in sloppy and strict code, and locals captured by closures keep their values.

function check(cond, what) {
    if (!cond)
        throw new Error("arguments-promoted-locals: " + what);
}
function sum(a, b) {
    var len = arguments.length - 2, s = 0, i;
    if (len === 1) s = arguments[2];
    else if (len > 1) for (i = 0; i < len; i++) s += arguments[i + 2];
    return s + a + b;
}
function mapped(a, b) {
    var t = 1;
    a = 10;
    t += arguments[0];
    arguments[1] = 20;
    return t + b + arguments.length;
}
function unmapped(a, b) {
    "use strict";
    var t = 1;
    a = 10;
    t += arguments[0];
    arguments[1] = 20;
    return t + b + arguments.length;
}
function whole(a) {
    var k = 3, args = arguments;
    k += args.length;
    return k + a + Array.prototype.slice.call(args, 1).join("");
}
function fwd(a) {
    var x = a * 2;
    return x + Math.max.apply(null, arguments);
}
function captured(a) {
    var n = arguments.length, get = function () { return n + a; };
    n += 5;
    return get();
}
function loop(a) {
    var s = 0, i;
    for (i = 0; i < arguments.length; i++) { s += arguments[i]; a++; }
    return s * 100 + a;
}
/* run as a module the file is strict code, where `arguments` never follows the parameters */
var sloppy = (function () { return this; })() !== undefined;
for (var r = 0; r < 3000; r++) {
    check(sum(1, 2) === 3 && sum(1, 2, 3) === 6 && sum(1, 2, 3, 4, 5) === 15, "sum");
    check(mapped(1, 2) === (sloppy ? 33 : 6), "mapped " + mapped(1, 2));
    check(unmapped(1, 2) === 6, "unmapped " + unmapped(1, 2));
    check(whole(1, "a", "b") === "7ab", "whole " + whole(1, "a", "b"));
    check(fwd(1, 9, 4) === 11, "fwd");
    check(captured(1, 2) === 8, "captured");
    check(loop(1, 2, 3) === 604, "loop " + loop(1, 2, 3));
}
