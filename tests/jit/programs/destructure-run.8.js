var TRAIN = true; 
var out = [];
function a(src) { var [x, y] = src; return x + "|" + y; }
function b(src) { let [x, y, z] = src; return [x, y, z].join("/"); }
function c(src) { const [x] = src; return typeof x + ":" + x; }
function cl(src) { var [x, y] = src; return function () { return x + y; }; }
function sw(src) { var [src2, y] = src; return src2 + y; }
var N = 400;
for (var i = 0; i < N; i++) { a([i, 2]); b([1, 2, 3, 4]); c([i]); cl([1, 2])(); sw([1, 2]); }
if (!TRAIN) {
  out.push(a([1]), a([]), a([1.5, "s", 3]), a([, 2]), a([1, , 3]), a("xy"), a(new Set([7, 8])), a(new Map([[1, 2], [3, 4]])));
  out.push(a({ length: 2, 0: 1, 1: 2, [Symbol.iterator]: Array.prototype[Symbol.iterator] }), a(new Int16Array([5, 6])));
  class Sub extends Array {} out.push(a(Sub.from([3, 4])));
  var own = [1, 2]; own[Symbol.iterator] = function* () { yield "o"; }; out.push(a(own));
  var lenx = [1, 2]; Object.defineProperty(lenx, "1", { get: function () { return "g"; } }); out.push(a(lenx));
  out.push(b([9]), b([1, 2, 3]), c([]), c([undefined, 1]), cl([3, 4])(), sw([[5], 6]));
  var ai = Object.getPrototypeOf([][Symbol.iterator]()), closed = 0;
  ai.return = function () { closed++; return {}; };
  out.push(a([1, 2, 3]), b([1, 2, 3, 4]), c([1, 2]), closed);
  delete ai.return;
  var on = ai.next; ai.next = function () { var r = on.call(this); if (!r.done) r.value = r.value * 10; return r; };
  out.push(a([1, 2]), c([4]));
  ai.next = on;
  var ap = Array.prototype[Symbol.iterator]; Array.prototype[Symbol.iterator] = function* () { yield "p"; yield "q"; };
  out.push(a([1, 2]), b([1, 2, 3]));
  Array.prototype[Symbol.iterator] = ap;
  Array.prototype[1] = "proto"; out.push(a([1]), a([1, 2])); delete Array.prototype[1];
  out.push(a([1, 2]), b([7, 8, 9]), c([0]));
}
print(out.join(","));
