var TRAIN = false;
var NL = String.fromCharCode(10);
var mode = 0;
var KA = "a", KB = "b";
function makeShapes() {
  var r = [], i, o;
  for (i = 0; i < 16; i++) {
    o = {};
    if (i & 1) o.pre1 = i;
    if (i & 2) o.pre2 = i;
    o.a = i;
    if (i & 4) o.mid = i;
    o.b = i * 2;
    if (i & 8) o.post = i;
    r.push(o);
  }
  return r;
}
function perturb(r) {
  if (mode === 1) Object.defineProperty(r[3], "a", { get: function () { return 1000; } });
  if (mode === 2) { delete r[5][KA]; r[5][KA] = 77; delete r[6][KB]; }
  if (mode === 3) { r[7] = Object.create({ a: 500, b: 3 }); var gp = {}; Object.defineProperty(gp, "a", { get: function () { return 600; } }); r[8] = Object.create(gp); }
  if (mode === 4) { r[9] = [1, 2]; r[9][KA] = 4; r[10] = "str"; r[11] = 12; r[12] = function () {}; r[12][KB] = 8; }
  if (mode === 5) r[13] = null;
}
function kMega(n) {
  var objs = makeShapes(), i, h = 0, o;
  if (mode) perturb(objs);
  for (i = 0; i < n; i++) {
    o = objs[i & 15];
    h = (h * 31 + o.a + o.b) | 0;
  }
  return h;
}
var out = ['train ' + kMega(20000)];
if (!TRAIN) {
  for (mode = 0; mode <= 4; mode++) out.push(kMega(20000));
  mode = 5; var t = ''; try { kMega(100); } catch (e) { t = e.name; }
  out.push(t);
}
var text = out.join(NL), hsh = 0, i;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
print(text);
