var TRAIN = true; 
function collect(n, k) {
  var a = [], i, s = 0;
  for (i = 0; i < n; i++) {
    a.push(i);
    if (k > 0 && i === k) a.push({ v: i });
    if (k > 0 && i === k + 1) a.push(i + 0.5);
    if (k > 0 && i === k + 2) a.push("s" + i);
  }
  for (i = 0; i < a.length; i++) {
    var e = a[i];
    s = (s * 31 + (typeof e === "number" ? e * 2 : typeof e === "object" ? e.v : e.length)) | 0;
  }
  return s * 1000 + a.length;
}
function dbl(n, k) {
  var a = [0.5], i, s = 0;
  for (i = 1; i < n; i++) { a.push(i * 0.25); if (k > 0 && i === k) a.push(null); }
  for (i = 0; i < a.length; i++) s = (s + (a[i] === null ? 7 : a[i])) | 0;
  return s + a.length;
}
function cbs(kind, n) {
  var a = [], i, h = 0;
  for (i = 0; i < n; i++) a.push(kind === 0 ? i : kind === 1 ? i + 0.5 : i % 3 === 0 ? "s" : i);
  var big = a.every(function (x) { return typeof x !== "number" || x >= 0; });
  a.forEach(function (x, j) { h = (h + (typeof x === "number" ? x * 2 : 5) + j) | 0; });
  var r = a.reduce(function (s, x) { return (s + (typeof x === "number" ? x : 1)) | 0; }, 0);
  var s2 = a.some(function (x) { return x === 7; });
  return h * 7 + r + (big ? 1 : 0) + (s2 ? 2 : 0);
}
function app(n, k) {
  var a = [], i, s = 0;
  for (i = 0; i < n; i++) a[i] = i * 3;
  if (k > 0) a[n] = { v: k };
  for (i = 0; i < n; i++) s = (s + a[i]) | 0;
  var b = Array(3);
  for (i = 0; i < 3; i++) b[i] = i + k;
  return s + a.length + b[2];
}
function drive(m) { var i, h = 0; for (i = 0; i < m; i++) h = (h * 31 + collect(40, TRAIN ? 0 : i % 5 === 0 ? 20 : 0) + dbl(30, TRAIN ? 0 : i % 7 === 0 ? 10 : 0) + cbs(i % 3, 24) + app(6, TRAIN ? 0 : i % 4)) | 0; return h; }
var out = ['train ' + drive(600)];
if (!TRAIN) out.push(drive(600), collect(10, 3), dbl(12, 4));
var text = out.join(','), hsh = 0, ti;
for (ti = 0; ti < text.length; ti++) hsh = (hsh * 31 + text.charCodeAt(ti)) | 0;
globalThis.result = hsh;
