var TRAIN = false;
function m2(a, b) { return [...a, ...b]; }
function m3(x, a, b) { return [x, ...a, 0, ...b]; }
function mlen(a, b) { var r = [...a, ...b]; r.push("p"); return r.length + ":" + r.join(","); }
function mone(a) { var r = [...a]; r[0] = "c"; return r; }
function h(n, a, b) { var s = "", i, r; for (i = 0; i < n; i++) { r = m2(a, b); s = r.length + "=" + r.join(","); } return s; }
function h3(n, a, b) { var s = "", i, r; for (i = 0; i < n; i++) { r = m3(i & 1, a, b); s = r.length + "=" + r.join(","); } return s; }
function hl(n, a, b) { var s = "", i; for (i = 0; i < n; i++) s = mlen(a, b); return s; }
function ho(n, a) { var s = "", i, r; for (i = 0; i < n; i++) { r = mone(a); s = r.join(",") + "|" + a.join(","); } return s; }
var N = TRAIN ? 20000 : 3, out = [];
function all(tag, a, b) {
  var fs = [function () { return h(N, a, b); }, function () { return h3(N, a, b); }, function () { return hl(N, a, b); },
            function () { return ho(N, a); }], res = [], k;
  for (k = 0; k < fs.length; k++) { try { res.push(fs[k]()); } catch (e) { res.push("E:" + e.constructor.name); } }
  out.push(tag + ":" + res.join(" ; "));
}
all("base", [1, 2, 3], [4, 5]);
if (!TRAIN) {
  all("empty", [], []);
  all("objs", [{}, "s"], [null, undefined]);
  all("long", [1, 2, 3, 4, 5, 6], [7, 8, 9, 10]);
  var holey = [1, , 3];
  all("holey", holey, [, 5]);
  Array.prototype[1] = "AP1";
  all("holeyproto", holey, [, 5]);
  delete Array.prototype[1];
  all("set", [1, 2], new Set([7, 8]));
  all("str", "abc", "xy");
  all("num", [1], 5);
  all("undef", [1], undefined);
  all("arraylike", [1], { length: 2, 0: "a", 1: "b" });
  var g = function* () { yield "g1"; yield "g2"; };
  all("gen", [1], { [Symbol.iterator]: g });
  var arrx = [1, 2, 3]; arrx.foo = 1; all("prop", arrx, [4, 5]);
  var own = [1, 2]; own[Symbol.iterator] = function* () { yield "own"; }; all("ownit", own, [4]);
  var ip = Object.getPrototypeOf([][Symbol.iterator]()), onext = ip.next;
  ip.next = function () { var r = onext.call(this); if (!r.done) r.value = "N" + r.value; return r; };
  all("next", [1, 2, 3], [4, 5]);
  ip.next = onext;
  all("restored", [1, 2, 3], [4, 5]);
  var oit = Array.prototype[Symbol.iterator];
  Array.prototype[Symbol.iterator] = function* () { yield "I"; };
  all("iter", [1, 2, 3], [4, 5]);
  Array.prototype[Symbol.iterator] = oit;
  var thr = { [Symbol.iterator]: function () { return { next: function () { throw new RangeError("it"); } }; } };
  all("throws", [1], thr);
  all("end", [1, 2, 3], [4, 5]);
}
(typeof print === "function" ? print : console.log)(out.join("\n"));
