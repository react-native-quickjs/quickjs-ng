/* C functions called from compiled code with no helper in between */
function log(x) { print(typeof x === "string" ? x : JSON.stringify(x)); }
function loop(f, n) { var r; for (var i = 0; i < (n || 400); i++) r = f(i); return r; }

/* missing arguments read as undefined, more than wanted are passed on */
log(loop(function (i) { return "abcdef".substring(2) + "abc".concat("d", 1, null, i & 1) + "a-b".split().length; }));
/* functions that are constructors too get no `this` */
log(loop(function (i) { return [String(i), Number("0x10"), Boolean(""), typeof Symbol("x"), Object(i) instanceof Number].join(); }));
/* native getters, with and without magic */
var M = new Map([[1, 2], [3, 4]]), S = new Set([1]), re = /a/gi, u8 = new Uint8Array(12);
log(loop(function (i) { return M.size + S.size * 10 + (re.global ? 100 : 0) + (re.sticky ? 1000 : 0) + re.flags + u8.byteLength + u8.length + u8.buffer.byteLength; }));
/* exceptions leave the frame as it was */
function thrower(i) { try { return i % 3 ? null.x : "abc".repeat(i % 2 ? -1 : 2); } catch (e) { return e.name; } }
log(loop(thrower)); log(thrower(3)); log(thrower(6));
/* the C function and its caller are both in a backtrace */
var trace = "";
function inner() { trace = new Error("t").stack; return 0; }
function viaSort(a) { return Array.from({ length: 2 }, inner); }
loop(viaSort); log(trace.split("\n").map(function (l) { return l.replace(/\(.*/, "").trim(); }).filter(Boolean).slice(0, 4).join("|"));
/* back into JS, objects made and dropped meanwhile */
var keep = [];
function churn(k, v) { var a = []; for (var i = 0; i < 20; i++) a.push({ i: i, s: "s" + i }); keep[v & 63] = a; return v; }
function cb(i) { var o = { a: i, b: { c: "x" + i } }; var s = JSON.stringify(o, function (k, v) { churn(k, i); return v; }); return s + o.b.c; }
log(loop(cb, 600));
/* results that are fresh strings, objects, numbers and doubles */
log(loop(function (i) { return "aBc".toUpperCase() + parseFloat("1.5") + Object.keys({ a: 1, b: i }).length + Object.create(null, {}).x + [3, 1, 2].join("+"); }));
/* `this` of a method is not an object */
log(loop(function (i) { return (i & 255).toString(16) + (i + 0.5).toFixed(2) + (1e21 + i).toString() + (i | 0).valueOf(); }));
Number.prototype.twice = function () { "use strict"; return this * 2; };
function tw(x) { return x.twice(); }
log(loop(tw)); log(tw(1.25)); String.prototype.twice = function () { return this + this; }; log(tw("ab")); log(loop(tw)); 
Number.prototype.toString = function () { return "changed"; };
log((function (i) { return i.toString(); })(5)); log(loop(function (i) { return (i & 1).toString(); }));
/* deep recursion through a C function ends as an error */
function deep(n) { return [n].map(function (x) { return Reflect.apply(deep, null, [x + 1]); }); }
try { deep(0); } catch (e) { log(e instanceof RangeError || e.name); }
log(loop(cb, 5));
