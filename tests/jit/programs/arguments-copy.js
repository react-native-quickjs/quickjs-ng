var TRAIN = false;
function sum(a, b) {
  var n = arguments.length - 2, s = 0, i;
  if (n === 1) s = arguments[2];
  else if (n > 1) for (i = 0; i < n; i++) s += arguments[i + 2];
  return s + a + b;
}
function strictSum(a) { "use strict"; var s = 0, i; for (i = 0; i < arguments.length; i++) s += arguments[i]; return s * 10 + a; }
function pick(a, k) { return arguments[k]; }
function cnt() { return arguments.length; }
function writer(a, b) { a = 100; return arguments[0] + arguments.length; }
function swriter(a, b) { "use strict"; a = 100; return arguments[0] + arguments.length; }
var obj = { base: 7, m: function (x) { var t = this.base, i; for (i = 1; i < arguments.length; i++) t += arguments[i]; return t + x; } };
function r1(N, v) { var h = 0, i; for (i = 0; i < N; i++) h = (h + sum(i, 1) + sum(i, 2, 3)) | 0; return h; }
function r2(N, v) { var h = 0, i; for (i = 0; i < N; i++) { if (i % 3 === 1) h ^= i; h = (h + sum(i, v, 3, 4, 5)) | 0; } return h; }
function r3(N, v) { var h = 0, i; for (i = 0; i < N; i++) { if (i % 3 === 1) h ^= i; h = (h + strictSum(i, 1, 2)) | 0; } return h; }
function r4(N, v) { var h = 0, i; for (i = 0; i < N; i++) { if (i % 3 === 1) h ^= i; h = (h + pick(i, v, 2) + pick(i, 1, 2)) | 0; } return h; }
function r5(N, v) { var h = 0, i; for (i = 0; i < N; i++) h = (h + obj.m(i, 1, v)) | 0; return h; }
function r6(N, v) { var h = 0, i; for (i = 0; i < N; i++) { if (i % 3 === 1) h ^= i; h = (h + sum(i, 2, 3, 4, 5, 6, 7, 8, 9, v, 11, 12, 13)) | 0; } return h; }
function r7(N, v) { var h = 0, i; for (i = 0; i < N; i++) h = (h + writer(i, v) + swriter(i, 1) + cnt(1, v)) | 0; return h; }
function run(N, v) { return [r1(N, v), r2(N, v), r3(N, v), r4(N, v), r5(N, v), r6(N, v), r7(N, v)].join(":"); }
var out = [];
out.push(run(TRAIN ? 200000 : 300, 2));
if (!TRAIN) {
  out.push(pick(1, 0), pick(1, 1), pick(1, 5), pick(1, -1), pick(1, "1"), pick(1, 1.5), pick("a", 2, "z"));
  out.push(sum(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13), sum(1), sum(), cnt(), cnt(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11));
  out.push(sum(1.5, "x", 3), sum(1, 2, {}), strictSum(1, 2.5, "q"), obj.m(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12));
  out.push(writer(1, 2), swriter(1, 2), writer(1));
  Object.prototype[5] = "proto5"; Object.prototype[1] = "proto1";
  out.push(pick(1, 5), pick(1, 6), pick(9));
  delete Object.prototype[5]; delete Object.prototype[1];
  out.push(pick(1, 5), pick(9));
  out.push(run(50, 1.5), run(50, "s"), run(5, {}));
  Object.prototype[3] = "p3"; out.push(run(3, 2)); delete Object.prototype[3];
}
print(out.join(","));
