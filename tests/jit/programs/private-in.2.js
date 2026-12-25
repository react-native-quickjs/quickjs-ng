var TRAIN = true; 
var NL = String.fromCharCode(10);
class P {
  #x = 1; #m() { return 1; }
  static has(o) { return #x in o; }
  static hasM(o) { return #m in o; }
}
class Q { #x = 2; static has(o) { return #x in o; } }
function kField(n, objs) {
  var i, h = 0;
  for (i = 0; i < n; i++) h = (h * 31 + (P.has(objs[i & 7]) ? 1 : 0)) | 0;
  return h;
}
function kMethod(n, objs) {
  var i, h = 0;
  for (i = 0; i < n; i++) h = (h * 31 + (P.hasM(objs[i & 7]) ? 1 : 0)) | 0;
  return h;
}
function kOther(n, objs) {
  var i, h = 0;
  for (i = 0; i < n; i++) h = (h * 31 + (Q.has(objs[i & 7]) ? 1 : 0)) | 0;
  return h;
}
var mk = function () { return [new P(), {}, new P(), { x: 1 }, new P(), [], new P(), function () {}]; };
var out = ['train ' + kField(4000, mk()) + ' ' + kMethod(4000, mk()) + ' ' + kOther(4000, mk())];
if (!TRAIN) {
  var objs = mk();
  out.push(kField(4000, objs), kMethod(4000, objs), kOther(4000, objs));
  /* an object of another class, a Proxy around an instance, a frozen instance, a subclass instance */
  class S extends P {}
  var frozen = Object.freeze(new P());
  var other = [new Q(), new Proxy(new P(), {}), frozen, new S(), new P(), Object.create(new P()), new Q(), new P()];
  out.push(kField(4000, other), kMethod(4000, other), kOther(4000, other));
  var t = '';
  try { kField(10, [1, 1, 1, 1, 1, 1, 1, 1]); } catch (e) { t = e.name; }
  out.push(t);
  t = '';
  try { kMethod(10, [null, 1, 1, 1, 1, 1, 1, 1]); } catch (e) { t = e.name; }
  out.push(t);
}
var text = out.join(NL), hsh = 0, i;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
print(text);
