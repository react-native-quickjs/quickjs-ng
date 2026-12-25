var TRAIN = false;
var ctx = 0;
function Box(a, b) { this.a = a; this.b = b; }
function inner(box, i) { return (box.a + i + ctx) | 0; }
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
  var box = new Box(5, 7), h = 0, i;
  ctx = 0;
  for (i = 0; i < n; i++) h = (h * 31 + work(box, i)) | 0;
  return (h + ctx) | 0;
}
var out = [], t = 0, i;
for (i = 0; i < 60; i++) t = (t + loop(3000)) | 0;
out.push('train ' + t);
if (!TRAIN) {
  function thrower(box, i) { if (box.a < 0) throw new Error('neg'); return box.a + i; }
  function work2(box, i) { var prev = ctx; ctx |= 4; try { return thrower(box, i); } finally { ctx = prev; } }
  function tr(f, box, i) { try { return f(box, i) + ':' + ctx; } catch (e) { return 'E' + e.message + ':' + ctx; } }
  out.push(tr(work, new Box(1, 2), 3) + tr(work, new Box(-5, 2), 3) + tr(work, { a: 'x', b: 1 }, 2) + tr(work, { a: 1.5, b: 1 }, 2));
  out.push(tr(work2, new Box(1, 2), 3) + tr(work2, new Box(-1, 2), 3) + tr(work, null, 1));
  var big = new Box(2147483647, 1);
  out.push(tr(work, big, 1) + tr(work, big, 2));
  out.push(loop(50) + ' ' + ctx);
  Box.prototype.a = 3;
  out.push(loop(50) + ' ' + ctx);
}
var text = out.join('\n'), hsh = 0;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
globalThis.dump = text;
