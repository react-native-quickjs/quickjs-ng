var TRAIN = true; 
var ctx = 0;
function Big(a, b) {
  this.a = a; this.b = b; this.f2 = null; this.f3 = null; this.f4 = null; this.f5 = null; this.f6 = null; this.f7 = null; this.f8 = null;
  this.f9 = null; this.f10 = null; this.f11 = null; this.f12 = null; this.f13 = null; this.f14 = null; this.f15 = null; this.f16 = 0; this.lanes = 0;
}
function mk(a, b) { return new Big(a, b); }
var hook = function (b, i) { };
function inner(box, i) { return (box.lanes + box.b + i + ctx) | 0; }
function work(box, i) {
  var prev = ctx;
  ctx |= 2;
  try {
    return inner(box, i);
  } finally {
    ctx = prev;
  }
}
function loop(n) {
  var box = mk(5, 7), h = 0, i;
  box.lanes = 5;
  ctx = 0;
  for (i = 0; i < n; i++) { hook(box, i); h = (h * 31 + work(box, i)) | 0; }
  return (h + ctx) | 0;
}
function other(b) { return (b.a + b.b + b.count) | 0; }
var out = [], t = 0, i;
var extra = mk(1, 2); extra.count = 3;     /* the class has a longer shape: its layout is a prefix of another's */
for (i = 0; i < 60; i++) t = (t + loop(3000) + other(extra)) | 0;
out.push('train ' + t);
if (!TRAIN) {
  out.push(loop(50));
  hook = function (b, i) { if (i === 3) { delete b.b; b.b = 100; } };           /* a base field moves to the end */
  out.push(loop(50));
  hook = function (b, i) { if (i === 5) { delete b.lanes; } };                  /* a base field is gone */
  try { out.push(loop(50)); } catch (e) { out.push('E'); }
  hook = function (b, i) { if (i === 4) { b.count = i; b.zz = 1; } };           /* fields appended */
  out.push(loop(50));
  hook = function (b, i) { if (i === 2) { Object.defineProperty(b, 'lanes', { get: function () { return 11; } }); } };
  out.push(loop(50));
  hook = function (b, i) { if (i === 6) { Object.setPrototypeOf(b, { lanes: 1 }); } };
  out.push(loop(50));
}
var text = out.join('\n'), hsh = 0;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
globalThis.dump = text;
