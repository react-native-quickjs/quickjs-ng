var TRAIN = true; 
function M() { this.te = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]; }
M.prototype.mul = function (a, b) {
  var ae = a.te, be = b.te, te = this.te, i, j;
  for (i = 0; i < 4; i++) for (j = 0; j < 4; j++)
    te[j * 4 + i] = ae[i] * be[j * 4] + ae[4 + i] * be[j * 4 + 1] + ae[8 + i] * be[j * 4 + 2] + ae[12 + i] * be[j * 4 + 3];
  return this;
};
var out = [], t = 0, i, a = new M(), b = new M(), c = new M();
a.te[12] = 0.5; b.te[0] = 0.99; b.te[5] = 1.01;
for (i = 0; i < 4000; i++) { c.mul(a, b); t = (t + (c.te[0] * 1000 | 0) + (c.te[12] * 1000 | 0)) | 0; }
out.push('train ' + t);
if (!TRAIN) {
  function show(f) { try { return String(f()); } catch (e) { return 'E:' + e.name; } }
  function dump(m) { return m.te.map(function (x) { return Math.round(x * 1e6) / 1e6; }).join(','); }
  out.push(show(function () { var x = new M(), y = new M(); x.te[3] = 2; y.te[7] = 3; x.mul(x, y); return dump(x); }));
  out.push(show(function () { var x = new M(), y = new M(); x.te[3] = 2; y.te[7] = 3; y.mul(x, y); return dump(y); }));
  out.push(show(function () { var x = new M(); x.te[1] = 2; x.mul(x, x); return dump(x); }));
  out.push(show(function () { var x = new M(), y = new M(); x.te = []; x.mul(y, y); return dump(x); }));
  out.push(show(function () { var x = new M(), y = new M(); x.te = [1, 2]; x.mul(y, y); return dump(x); }));
  out.push(show(function () { var x = new M(), y = new M(); y.te = y.te.slice(0, 9); x.mul(x, y); return dump(x); }));
  out.push(show(function () { var x = new M(), y = new M(); y.te = new Float64Array(16).fill(2); x.mul(x, y); return dump(x); }));
  out.push(show(function () { var x = new M(), y = new M(); x.te = new Float64Array(16); x.mul(y, y); return dump(x); }));
  out.push(show(function () { var x = new M(), y = new M(); var h = y.te.slice(); delete h[5]; y.te = h; x.mul(x, y); return dump(x); }));
  out.push(show(function () { var x = new M(), y = new M(); x.te[2] = 'a'; x.mul(x, y); return dump(x); }));
  out.push(show(function () { var x = new M(), y = new M(); y.te[1] = 1e300; x.te[1] = 1e300; x.mul(x, y); return dump(x); }));
  function grow(a, n) {
    var r = [], s = 0, i;
    for (i = 0; i < n; i++) { r[i] = a[i % a.length] * 2 + (i > 0 ? r[i - 1] : 0); s = (s + r[i]) | 0; }
    return s + ':' + r.length;
  }
  for (i = 0; i < 3000; i++) grow([1, 2, 3], 20);
  out.push(show(function () { return grow([1, 2, 3], 50) + '|' + grow([1.5, 2.5], 7) + '|' + grow([], 3) + '|' + grow(new Float64Array([1, 2]), 5); }));
  function self(a, n) {
    var i, s = 0;
    for (i = 0; i < n; i++) { a[i + 1] = a[i] + a[0] + 1; s = (s + a[i + 1]) | 0; }
    return s + ':' + a.length;
  }
  for (i = 0; i < 3000; i++) self([1, 2, 3, 4, 5, 6], 5);
  out.push(show(function () { return self([1], 10) + '|' + self([1, 2, 3], 2) + '|' + self([0.5, 1, 2, 3, 4, 5], 5); }));
}
var text = out.join('\n'), hsh = 0;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
globalThis.dump = text;
