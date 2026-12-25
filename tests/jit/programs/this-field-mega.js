var TRAIN = false;
var NL = String.fromCharCode(10);
function mkClass(extra) {
  function C(a) { this.a = a; this.pad = extra; }
  C.prototype.render = function (i) { return this.a + i + this.pad; };
  return C;
}
function mkObjs() {
  var cs = [], objs = [], i, o;
  for (i = 0; i < 6; i++) cs.push(mkClass(i * 3 + 1));
  for (i = 0; i < 6; i++) { o = new cs[i](i); if (i & 1) o["x" + i] = i; objs.push(o); }
  return objs;
}
var shared = function (i) { return this.a + i + this.pad; };
function kMega(n, objs) {
  var i, h = 0;
  for (i = 0; i < n; i++) h = (h * 31 + objs[i % 6].render(i)) | 0;
  return h;
}
function kShared(n, objs) {
  var i, h = 0;
  for (i = 0; i < n; i++) h = (h * 31 + shared.call(objs[i % objs.length], i)) | 0;
  return h;
}
var out = ['train ' + kMega(6000, mkObjs()) + ' ' + kShared(6000, mkObjs())];
if (!TRAIN) {
  out.push(kMega(6000, mkObjs()), kShared(6000, mkObjs()));
  /* receivers the profile never saw: a getter, a field on the prototype, a missing field, a Proxy, an array, a primitive string */
  var odd = [
    { get a() { return 5; }, pad: 1 },
    Object.create({ a: 2, pad: 3 }),
    { pad: 4 },
    new Proxy({ a: 7, pad: 8 }, {}),
    Object.assign([1, 2], { a: 9, pad: 10 }),
    new (mkClass(2))(3)
  ];
  out.push(kShared(6000, odd));
  var t = '';
  try { kShared(10, [null, null, null, null, null, null]); } catch (e) { t = e.name; }
  out.push(t);
  var str = ''; for (var j = 0; j < 20; j++) str += shared.call('ab', j);
  out.push(str);
}
var text = out.join(NL), hsh = 0, i;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
print(text);
