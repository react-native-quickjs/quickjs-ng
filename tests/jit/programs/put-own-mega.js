var TRAIN = false;
var NL = String.fromCharCode(10);
function mkShapes() {
  var r = [], i, o;
  for (i = 0; i < 8; i++) {
    o = {};
    if (i & 1) o.p = i;
    if (i & 2) o.q = i;
    o.a = i;
    if (i & 4) o.z = i;
    r.push(o);
  }
  return r;
}
function kPut(n, objs) {
  var i, o, h = 0;
  for (i = 0; i < n; i++) {
    o = objs[i & 7];
    o.a = o.a + 1;
    h = (h * 31 + o.a) | 0;
  }
  return h;
}
function sum(objs) { var i, s = ''; for (i = 0; i < objs.length; i++) s += objs[i].a + ','; return s; }
var out = ['train ' + kPut(4000, mkShapes())];
if (!TRAIN) {
  var objs = mkShapes();
  out.push(kPut(4000, objs), sum(objs));
  /* a setter, a frozen object, a prototype holding the field, an array with the field, a value of every kind, a prototype object stored to */
  var log = [];
  var withSet = []; var j;
  for (j = 0; j < 8; j++) withSet.push(Object.defineProperty({ k: j }, 'a', { get: function () { return 1; }, set: function (v) { log.push(v); }, enumerable: true }));
  out.push(kPut(40, withSet), log.length + ':' + log[0] + ':' + log[39]);
  var fr = mkShapes(); fr[3] = Object.freeze({ a: 5 });
  var t = ''; try { out.push(kPut(40, fr)); } catch (e) { t = e.name; } out.push(t, sum(fr));
  var inh = []; for (j = 0; j < 8; j++) inh.push(Object.create({ a: j }));
  out.push(kPut(40, inh), sum(inh), Object.getPrototypeOf(inh[0]).a);
  var arr = []; for (j = 0; j < 8; j++) { var x = [j]; x.a = j; arr.push(x); }
  out.push(kPut(40, arr), sum(arr));
  var proto = []; for (j = 0; j < 8; j++) { var pp = { a: j }; Object.create(pp); proto.push(pp); }
  out.push(kPut(40, proto), sum(proto));
  var vals = mkShapes(); var o2 = vals[2];
  var strs = []; for (j = 0; j < 8; j++) strs.push({ a: 'x' + j, b: j });
  out.push(kPut(40, strs), sum(strs));
}
var text = out.join(NL), hsh = 0, i;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
print(text);
