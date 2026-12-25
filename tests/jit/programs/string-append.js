var TRAIN = false;
var parts = ["a", 1, "bc", 2.5, true, null, "d", undefined, -7, 0.1];
function build(n) {
  var h = 0, i, j, s, t;
  for (i = 0; i < n; i++) {
    s = "";
    for (j = 0; j < 4; j++) s += parts[(i + j) % parts.length];
    t = s + ":" + (i & 63);
    h = (h * 31 + s.length + t.length + t.charCodeAt(t.length - 1)) | 0;
  }
  return h;
}
function keep(vals) {
  var s = "", held = [], other, k, f;
  for (k = 0; k < vals.length; k++) {
    s += vals[k];
    if (k === 1) other = s;
    if (k === 2) held.push(s);
    if (k === 3) f = function () { return s; };
  }
  return s + '|' + other + '|' + held[0] + '|' + f() + '|' + (s + '!') + '|' + s;
}
function twice(vals) {
  var s = "x", u;
  for (var k = 0; k < vals.length; k++) { u = s; s += vals[k]; s += vals[k]; }
  return s + '/' + u;
}
var out = [], t = 0, i;
for (i = 0; i < 3000; i++) t = (t + build(40)) | 0;
for (i = 0; i < 3000; i++) t = (t + keep(["a", 1, 2.5, true]).length + twice([1, "b"]).length) | 0;
out.push('train ' + t);
if (!TRAIN) {
  function show(f) { try { return String(f()); } catch (e) { return 'E:' + e.name; } }
  out.push(show(function () { return build(1000); }));
  out.push(show(function () { return keep([NaN, Infinity, -0, 1e21]); }));
  out.push(show(function () { return keep([1e-7, 123456789012345680000, 0.000001, -1.5e300]); }));
  out.push(show(function () { return keep(["中", 1, "é", 2.5]); }));
  out.push(show(function () { return keep([1, "中", true, null]); }));
  out.push(show(function () { return keep([{ toString: function () { return 'T'; } }, 1, [1, 2], {}]); }));
  out.push(show(function () { return keep([Symbol('q'), 1, 2, 3]); }));
  out.push(show(function () { return keep([10n, 1, 2, 3]); }));
  out.push(show(function () { return keep([undefined, null, false, 0]); }));
  out.push(show(function () { return twice([1.5, true, "z", null]); }));
  out.push(show(function () { var s = ''; for (var k = 0; k < 300; k++) s += k % 3 === 0 ? k : k % 3 === 1 ? 0.5 : false; return s.length + ':' + s.slice(-20); }));
  out.push(show(function () { var s = 'é'; s += 1; s += 2.5; s += true; s += '中'; s += null; return s + s.length; }));
  out.push(show(function () { var a = 'q', b; for (var k = 0; k < 5; k++) { b = a; a += k; } return a + ',' + b; }));
}
var text = out.join('\n'), hsh = 0;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
globalThis.dump = text;
