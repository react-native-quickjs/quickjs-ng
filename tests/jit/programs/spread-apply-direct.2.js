var TRAIN = true; 
function sum3(a, b, c) { return "" + a + "|" + b + "|" + c; }
function cnt() { return arguments.length + ":" + Array.prototype.join.call(arguments, ","); }
function mut(a, b, c) { box.arr.length = 0; box.arr.push(9); return [a, b, c, box.arr.join()].join("/"); }
function thrower(a, b) { if (a === "boom") throw new Error("boom " + b); return a + b; }
var box = { arr: null };
function r1(n, arr) { var h = "", i; for (i = 0; i < n; i++) { h = sum3.apply(null, arr); } return h; }
function r2(n, arr) { var h = "", i; for (i = 0; i < n; i++) { h = sum3(...arr); } return h; }
function r3(n, arr) { var h = "", i; for (i = 0; i < n; i++) { h = cnt(i & 1, ...arr); } return h; }
function r4(n, f, arr) { var h = "", i; for (i = 0; i < n; i++) { h = f.apply({}, arr); } return h; }
function r5(n, arr) { var h = "", i; for (i = 0; i < n; i++) { box.arr = arr.slice(); h = mut.apply(null, box.arr); } return h; }
function r6(n, arr) { var h = "", i; for (i = 0; i < n; i++) { box.arr = arr.slice(); h = mut(...box.arr); } return h; }
function r7(n, arr) { var h = "", i; for (i = 0; i < n; i++) { try { h = thrower(...arr); } catch (e) { h = "caught " + e.constructor.name + (e.message.indexOf("boom") === 0 ? " " + e.message : ""); } } return h; }
function r8(n, arr) { var h = "", i; for (i = 0; i < n; i++) { try { h = thrower.apply(null, arr); } catch (e) { h = "caught " + e.constructor.name + (e.message.indexOf("boom") === 0 ? " " + e.message : ""); } } return h; }
var N = TRAIN ? 20000 : 3, out = [];
function all(tag, a3, a2) {
  var fs = [function () { return r1(N, a3); }, function () { return r2(N, a3); }, function () { return r3(N, a2); },
            function () { return r4(N, sum3, a3); }, function () { return r5(N, a3); }, function () { return r6(N, a3); },
            function () { return r7(N, a2); }, function () { return r8(N, a2); }], res = [], k;
  for (k = 0; k < fs.length; k++) { try { res.push(fs[k]()); } catch (e) { res.push("E:" + e.constructor.name); } }
  out.push(tag + ":" + res.join(" ; "));
}
all("base", [1, 2, 3], [4, 5]);
if (!TRAIN) {
  all("len", [1, 2], [4, 5, 6]);
  all("long", [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19], [1]);
  var holey = [1, , 3];
  all("holey", holey, [, 5]);
  Array.prototype[1] = "AP1";
  all("holeyproto", holey, [, 5]);
  delete Array.prototype[1];
  all("set", [1, 2, 3], new Set([7, 8]));
  all("str", "abc", "xy");
  all("boom", ["x", "y", "z"], ["boom", "b"]);
  out.push(r4(N, cnt, [1, 2, 3]), r4(N, function () { return this === undefined ? "u" : typeof this; }, [1, 2, 3]));
  out.push(r4(N, sum3, { length: 3, 0: "o0", 1: "o1", 2: "o2" }));
  var arrx = [1, 2, 3]; arrx.foo = 1; all("prop", arrx, [4, 5]);
  var ip = Object.getPrototypeOf([][Symbol.iterator]()), onext = ip.next;
  ip.next = function () { var r = onext.call(this); if (!r.done) r.value = "N" + r.value; return r; };
  all("next", [1, 2, 3], [4, 5]);
  ip.next = onext;
  all("restored", [1, 2, 3], [4, 5]);
  var oit = Array.prototype[Symbol.iterator];
  Array.prototype[Symbol.iterator] = function* () { yield "I"; yield "J"; yield "K"; };
  all("iter", [1, 2, 3], [4, 5]);
  Array.prototype[Symbol.iterator] = oit;
  var oap = Function.prototype.apply;
  Function.prototype.apply = function (t, a) { return "APPLY(" + a.length + ")"; };
  all("apply", [1, 2, 3], [4, 5]);
  Function.prototype.apply = oap;
  var osum = sum3;
  sum3 = function (a, b, c) { return "new " + a + b + c; };
  all("callee", [1, 2, 3], [4, 5]);
  sum3 = osum;
  all("end", [1, 2, 3], [4, 5]);
}
(typeof print === "function" ? print : console.log)(out.join("\n"));
