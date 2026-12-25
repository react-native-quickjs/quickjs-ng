var TRAIN = false;
var NL = String.fromCharCode(10);
function makeShapes() {
  var r = [], i, o;
  for (i = 0; i < 16; i++) {
    o = {};
    if (i & 1) o.pre1 = i;
    if (i & 2) o.mid = i * 2;
    o.a = i; o.b = i + 1; o.c = i + 2;
    if (i & 4) o.post = i * 3;
    if (i & 8) o.zz = 1;
    r.push(o);
  }
  return r;
}
var mixedMode = 0;
function makeMixed() {
  var acc = { get a() { return 40; }, b: 2, c: 3 };
  var proto = Object.create({ a: 9, pre1: 4 }); proto.b = 1;
  var arr = [10, 20, 30]; arr.a = 7;
  var base = makeShapes();
  if (mixedMode === 0) return base;
  return [acc, proto, arr, "str", 5, { 1: 11, a: 2 }, { a: 1, b: 2, c: 3 }, acc, proto, arr, base[0], base[1], base[2], base[3], base[4], base[5]];
}
function makeSym() { var sy = Symbol.for("s"); var os = { a: 1 }; os[sy] = 99; var r = [], i; for (i = 0; i < 16; i++) r.push(os); return r; }
function makeNull() { var r = [], i; for (i = 0; i < 16; i++) r.push(i < 15 ? { a: i } : null); return r; }
function kPlain(n) {
  var objs = makeShapes(), keys = ["a", "b", "c", "pre1", "mid", "post"], i, h = 0, o;
  for (i = 0; i < n; i++) {
    o = objs[i & 15];
    h = (h * 31 + (o[keys[i % keys.length]] | 0)) | 0;
  }
  return h;
}

function kMixed(n) {
  var objs = makeMixed(), keys = ["a", "b", "c", "length", "1", "0", "missing", "pre1"], i, h = 0, o;
  for (i = 0; i < n; i++) {
    o = objs[i & 15];
    h = (h * 31 + (o[keys[i % keys.length]] | 0)) | 0;
  }
  return h;
}

function kSym(n) {
  var objs = makeSym(), keys = ["a", Symbol.for("s")], i, h = 0, o;
  for (i = 0; i < n; i++) {
    o = objs[i & 15];
    h = (h * 31 + (o[keys[i % keys.length]] | 0)) | 0;
  }
  return h;
}

function kInt(n) {
  var objs = makeShapes(), keys = ["a", 1, "b", 0], i, h = 0, o;
  for (i = 0; i < n; i++) {
    o = objs[i & 15];
    h = (h * 31 + (o[keys[i % keys.length]] | 0)) | 0;
  }
  return h;
}

function kNull(n) {
  var objs = makeNull(), keys = ["a"], i, h = 0, o;
  for (i = 0; i < n; i++) {
    o = objs[i & 15];
    h = (h * 31 + (o[keys[i % keys.length]] | 0)) | 0;
  }
  return h;
}

var out = ['train ' + kPlain(6000) + ' ' + kMixed(6000) + ' ' + kSym(3000) + ' ' + kInt(3000)];
if (!TRAIN) {
  out.push(kPlain(6000));
  mixedMode = 1;
  out.push(kMixed(6000));
  out.push(kSym(3000));
  out.push(kInt(3000));
  var t = ''; try { kNull(100); } catch (e) { t = e.name; }
  out.push(t);
}
var text = out.join(NL), hsh = 0, i;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
print(text);
