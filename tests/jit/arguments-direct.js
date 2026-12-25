// arguments.length and arguments[i] where no arguments object is made: in functions built into their caller and in their own code, with few and many
// arguments, places past the end, parameters assigned to, values of several types.
function check(got, want, what) { if (got !== want) throw Error(what + ": " + String(got) + " instead of " + String(want)); }
function sum() { var r = 0; for (var i = 0; i < arguments.length; i++) r += arguments[i]; return r; }
function count(a, b) { return arguments.length; }
function second() { return arguments[1]; }
function set(a, b) { "use strict"; a = 10; var r = 0; for (var i = 0; i < arguments.length; i++) r += arguments[i]; return r + a; }
var sloppy = Function("a", "b", "a = 10; var r = 0; for (var i = 0; i < arguments.length; i++) r += arguments[i]; return r + a;");
function text() { var s = ""; for (var i = 0; i < arguments.length; i++) s += arguments[i] + ","; return s; }
function past(n) { var s = ""; for (var i = 0; i <= n; i++) s += typeof arguments[i]; return s; }
function max() { var m = arguments[0]; for (var i = 1; i < arguments.length; i++) if (arguments[i] > m) m = arguments[i]; return m; }
function big() { var r = 0, i, k; for (k = 0; k < 40; k++) for (i = 0; i < arguments.length; i++) { r = (r + arguments[i] * k) | 0; if (r & 1) r ^= 3; else r += 1; if (r > 1e6) r -= 1e6; if (r < -1e6) r += 1e6; } return r; }
var o = { v: 1 }, t = 0;
for (var i = 0; i < 6000; i++) {
  check(sum(1, 2, 3, 4), 10, "sum"); check(sum(), 0, "none"); check(sum(i), i, "one"); check(sum(1.5, i, 2), i + 3.5, "mixed numbers"); check(count(), 0, "count 0"); check(count(1, 2, 3), 3, "count 3");
  check(second(1, o), o, "second"); check(set(1, 2, 3), 1 + 2 + 3 + 10, "assigned, strict"); check(sloppy(1, 2, 3), 10 + 2 + 3 + 10, "assigned, sloppy"); check(sloppy(1), 20, "assigned, one passed");
  t += max(i, 5, i * 2, 7);
}
print("max", t);
for (var i = 0; i < 1500; i++) { check(text("a", 1, null, undefined, 2.5, true), "a,1,null,undefined,2.5,true,", "text"); check(second(1), undefined, "past the end"); check(past(1, 2, "x"), "numbernumber", "in range"); check(past(3), "numberundefinedundefinedundefined", "past the end in a loop"); }
var want = 0; for (var i = 0; i < 600; i++) { var x = big(1, 2, 3, i, 5, 6, 7, 8, 9, 10, 11, 12); if (i === 3) want = x; } check(big(1, 2, 3, 3, 5, 6, 7, 8, 9, 10, 11, 12), want, "many"); print("big", want, x);
Object.prototype[5] = "p"; check((function () { return arguments[5]; })(1), "p", "from the prototype"); delete Object.prototype[5];
function neg(i) { return arguments[i]; } for (var i = 0; i < 2000; i++) check(neg(0), 0, "0"); check(neg(-1), undefined, "-1"); check(neg("length"), 1, "a name"); check(neg(0.5), undefined, "a half"); check(neg("0"), "0", "a digit");
function keep() { return function () { return keep.arguments_; }; } function lots() { return arguments[arguments.length - 1]; } var l = []; for (var i = 0; i < 300; i++) l.push(i); for (var i = 0; i < 2000; i++) check(lots.apply(null, l), 299, "300 arguments");
print("arguments-direct: ok");
