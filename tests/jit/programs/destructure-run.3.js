var TRAIN = false;
var out = [];
function sum(m) { var h = 0, k, v; for ([k, v] of m) h = (h * 31 + v + String(k).length) | 0; return h; }
function last(m) { var k, v; for ([k, v] of m) ; return [k, v].join(":"); }
function del(m) { var k, v, s = []; for ([k, v] of m) { s.push(k); if (k === "a") { m.delete("b"); m.set("z", 26); } } return s.join(""); }
function brk(m) { var k, v, s = 0; for ([k, v] of m) { if (v > 2) break; if (v === 1) continue; s += v; } return s + ":" + k; }
function* gen(m) { var k, v; for ([k, v] of m) yield k + v; }
function nest(m) { var k, v, k2, v2, s = 0; for ([k, v] of m) for ([k2, v2] of m) s = (s + v * v2) | 0; return s; }
function three(m) { var a, b, c; for ([a, b, c] of m) ; return String(c); }
function one(m) { var a; for ([a] of m) ; return a; }
var M = new Map([["a", 1], ["b", 2], ["c", 3]]);
for (var i = 0; i < 400; i++) { sum(M); last(M); brk(M); nest(M); three(M); one(M); for (var g of gen(M)) ; del(new Map([["a", 1], ["b", 2], ["c", 3]])); }
if (!TRAIN) {
  out.push(sum(M), last(M), brk(M), nest(M), three(M), one(M), [...gen(M)].join());
  out.push(del(new Map([["a", 1], ["b", 2], ["c", 3]])));
  var mx = new Map([[1, 1.5], [2.5, "s"], [{}, null], ["x", undefined]]);
  out.push(sum(mx), last(mx), brk(mx), nest(new Map([[1, 0.5], [2, 2]])), [...gen(mx)].join());
  out.push(sum(new Set([1, 2, 3]).entries()), last(new Set(["p", "q"]).entries()), sum([[1, 2], [3, 4]]), last([[5, 6]]), last(new Map()));
  out.push(sum(M.entries()), last(M.keys()), last(new Map([[1, [7, 8]]]).values()));
  class MM extends Map {} out.push(sum(new MM([["u", 9]])));
  var MI = Object.getPrototypeOf(new Map().entries()), on = MI.next;
  MI.next = function () { var r = on.call(this); if (!r.done) r.value = [r.value[0] + "!", r.value[1] * 2]; return r; };
  out.push(sum(M), last(M));
  MI.next = on;
  var ai = Object.getPrototypeOf([][Symbol.iterator]()), cl = 0; ai.return = function () { cl++; return {}; };
  out.push(three(M), one(M), cl);
  delete ai.return;
  out.push(sum(M), last(M), one(M));
}
print(out.join(","));
