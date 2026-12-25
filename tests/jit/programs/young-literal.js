var TRAIN = false;
var NL = String.fromCharCode(10);
var mode = 0;
function Holder() { this.p = null; this.q = null; this.n = 0; }
function setup() {
  var hs = [], i;
  for (i = 0; i < 64; i++) hs.push(new Holder());
  return hs;
}
function kLit(n) {
  var hs = setup(), keep = [], m = new Map(), wm = new WeakMap(), i, h = 0, o, inner, last = null;
  for (i = 0; i < n; i++) {
    inner = { v: i & 1023, w: 2 };
    o = { id: i, c: inner, s: "k" };
    if ((i & 63) === 0) keep.push(o);
    if ((i & 255) === 3) m.set(i, o);
    if ((i & 511) === 5) wm.set(o, i);
    hs[i & 63].p = o;
    if ((i & 7) === 0) hs[(i * 5) & 63].q = inner;
    if (o === last) h = (h + 1000) | 0;
    last = o;
    h = (h * 31 + hs[(i * 3) & 63].n + (hs[(i * 3) & 63].p === null ? 0 : hs[(i * 3) & 63].p.c.v) + inner.w) | 0;
  }
  for (i = 0; i < keep.length; i++) h = (h * 7 + keep[i].id + keep[i].c.v) | 0;
  m.forEach(function (v, k) { h = (h * 3 + v.id - k + v.c.w) | 0; });
  for (i = 0; i < 64; i++) h = (h + (hs[i].q === null ? 1 : hs[i].q.v) + hs[i].p.id) | 0;
  if (mode === 1) { Object.freeze(keep[1]); try { keep[1].id = 5; } catch (e) {} h = (h + keep[1].id) | 0; }
  if (mode === 2) { Object.defineProperty(keep[2], "id", { get: function () { return 77; } }); h = (h + keep[2].id) | 0; }
  return h;
}
var out = ['train ' + kLit(30000)];
if (!TRAIN) {
  for (mode = 0; mode <= 2; mode++) out.push(kLit(300000));
}
var text = out.join(NL), hsh = 0, i;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
print(text);
