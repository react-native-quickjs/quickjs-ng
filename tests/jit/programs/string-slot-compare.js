var TRAIN = false;
function pick(o) {
  var k, s = arguments.length - 1, r = [];
  for (k in o) {
    if (k !== "key" && k != "__self" && k !== "__source") { s = (s + k.length) | 0; r.push(k); }
    if (k === "id") s = (s + 100) | 0;
  }
  return s + ":" + r.join(",");
}
function drive(objs, n) { var i, h = ""; for (i = 0; i < n; i++) h = pick(objs[i % objs.length]); return h; }
var out = [], i, W = String.fromCharCode(1078), E = String.fromCharCode(233), S = String.fromCharCode(0xd83d, 0xde00), Z = String.fromCharCode(0);
var base = [{ id: 1, key: 2, name: 3 }, { id: 4, __self: 5, extra: 6 }, { a: 1, __source: 2 }];
out.push('train ' + drive(base, 6000));
if (!TRAIN) {
  out.push(drive(base, 3000));
  var o1 = { key: 2, id: 4, 7: 5, __self: 6 }; o1[W + 'key'] = 1; o1['k' + E + 'y'] = 3;
  out.push(pick(o1));
  var o2 = { id: 4, ke: 5, keyy: 6, __sourc: 7 }; o2[S] = 1; o2['key' + Z] = 2; o2[''] = 3;
  out.push(pick(o2));
  out.push(pick([10, 20, 30]));
  out.push(pick("abc"));
  out.push(pick({ 1: 1, 2: 2, 10: 3, id: 4 }));
  var o3 = {}; o3[W] = 1;
  out.push(drive([{ id: 1, key: 1 }, o3], 1000));
}
var text = out.join('\n'), hsh = 0;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
globalThis.dump = text;
