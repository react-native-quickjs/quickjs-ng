var TRAIN = true; 
var NL = String.fromCharCode(10);
var hasOwn = Object.prototype.hasOwnProperty;
function count(o, extra) {
  var k, c = 0;
  for (k in o) if (hasOwn.call(o, k) && k !== "key") c = (c * 3 + k.length) | 0;
  if (hasOwn.call(o, extra)) c = (c + 1000) | 0;
  return c;
}
function kOwn(n, mode) {
  var objs = [], i, h = 0, o;
  for (i = 0; i < 8; i++) { o = { a: i, key: 1, style: 2 }; if (i & 1) o.ref = 3; objs.push(o); }
  if (mode === 1) {
    objs[1] = [1, 2, 3];
    objs[2] = new Proxy({ a: 1 }, { getOwnPropertyDescriptor: function (t, k) { return k === "zz" ? undefined : Reflect.getOwnPropertyDescriptor(t, k); } });
    objs[3] = new String("str");
    objs[4] = (function () { return arguments; })(1, 2);
    delete objs[5].style;
    Object.defineProperty(objs[6], "acc", { get: function () { return 1; }, enumerable: true });
    objs[7] = Object.create({ inherited: 1 });
  }
  for (i = 0; i < n; i++) {
    o = objs[i & 7];
    h = (h * 31 + count(o, (i & 3) === 0 ? "style" : (i & 3) === 1 ? "0" : (i & 3) === 2 ? "length" : "inherited")) | 0;
  }
  return h;
}
var out = ['train ' + kOwn(20000, 0)];
if (!TRAIN) { out.push(kOwn(20000, 0)); out.push(kOwn(20000, 1)); out.push(kOwn(20000, 0)); }
print(out.join(NL));
