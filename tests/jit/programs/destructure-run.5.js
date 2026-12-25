var TRAIN = true; 
// exits inside the run: trained on ints, then doubles, strings, objects reach the typed locals
function a(arr) { var p, q, r; [p, q, r] = arr; return (p + q) * 2 + (r === undefined ? 7 : r); }
function b(arr) { var [x, y] = arr; return x + "|" + y; }
function c(n, mk) { var s = 0, i, u, v; for (i = 0; i < n; i++) { [u, v] = mk(i); s = (s + u * 3 + v) | 0; } return s; }
function d(arr) { try { var [x, y] = arr; return x - y; } finally { d.n = (d.n | 0) + 1; } }
function e(arr) { for (var i = 0; i < 3; i++) { var [x, y] = arr; if (x > 1) break; if (y > 0) continue; } return [x, y].join(); }
function* g(arr) { var [x, y] = arr; yield x; yield y; }
var out = [];
var N = TRAIN ? 300 : 300;
for (var i = 0; i < N; i++) { a([i, i + 1, i + 2]); b([i, 2]); d([i, 1]); e([i, 0]); }
c(N, function (i) { return [i & 7, i & 3]; });
for (var j of g([1, 2])) out.push(j);
if (!TRAIN) {
  out.push(a([1.5, 2, 3]), a([1, 2]), a([1]), a([]), a([1, 2, 3, 4]), a(["s", 1, 2]), a([{}, 1, 2]));
  out.push(b([1.25, "z"]), b([1]), b("ab"), b(new Set([5, 6])), b(new Map([[1, 2]])), b(new Int8Array([3, 4])));
  var hole = [1, , 3]; out.push(b(hole));
  class Sub extends Array {} var sa = Sub.from([8, 9]); out.push(b(sa));
  var own = [1, 2]; own[Symbol.iterator] = function* () { yield "o1"; yield "o2"; }; out.push(b(own));
  out.push(c(50, function (i) { return i & 1 ? [i / 3, 0.5] : [i, 1]; }));
  out.push(d([2.5, 1]), d.n, e([2.5, 0]), e([0, 1]));
  for (var j2 of g([1.5, "w"])) out.push(j2);
  var ai = Object.getPrototypeOf([][Symbol.iterator]());
  var on = ai.next; ai.next = function () { var r = on.call(this); if (!r.done) r.value = typeof r.value === "number" ? r.value * 10 : r.value; return r; };
  out.push(a([1, 2, 3]), b([4, 5]));
  ai.next = on;
  var closed = 0; ai.return = function () { closed++; return {}; };
  out.push(a([1, 2, 3, 4]), b([1, 2, 3]), closed);
  delete ai.return;
  var ap = Array.prototype[Symbol.iterator]; Array.prototype[Symbol.iterator] = function* () { yield 100; yield 200; };
  out.push(a([1, 2, 3]), b([1, 2]));
  Array.prototype[Symbol.iterator] = ap;
  out.push(a([1, 2, 3]), b([1, 2]));
}
print(out.join(","));
