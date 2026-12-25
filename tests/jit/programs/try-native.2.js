var log = [];
function boom(x) { if (x === 13) throw new Error('b' + x); return x; }
function t1(o, flags) {
  var a = 0, c = 0, props = o;
  try {
    if (flags & 4) a = props.id;
    if (flags & 2) c = boom(props.id);
    a = (a + c) | 0;
  } catch (e) { a = -1; }
  return a;
}
function t2(arr) {
  var n = 0;
  try {
    for (var x of arr) { n = (n + x) | 0; if (x > 3) break; }
  } catch (e) { n = -2; }
  return n;
}
function t3(v) {
  var r = 0;
  try {
    try { if (v & 1) r = boom(v); else r = 1; } finally { r = (r + 100) | 0; }
  } catch (e) { r = (r - 1000) | 0; }
  return r;
}
var TRAIN = true; 
var out = [], tot = 0, i;
for (i = 0; i < 3000; i++) tot = (tot + t1({ id: i & 7 }, 6) + t2([1, 2, 3]) + t3(i & 6)) | 0;
out.push('train ' + tot);
if (!TRAIN) {
  out.push(t1({ id: 13 }, 2), t1(null, 4), t1({ id: 5 }, 6), t1({ id: 1 }, 0));
  out.push(t1({ id: 3 }, 4.5), t1({ id: 3 }, '4'), t1({ id: 3 }, { valueOf() { log.push('v'); return 4; } }), t1({ id: 3 }, undefined), t1({ id: 3 }, null));
  out.push(t2([5, 1]), t2([]), t2({ [Symbol.iterator]() { throw new Error('it'); } }), t2([1, 2, 3, 4, 5]));
  out.push(t3(13), t3(2), t3(1), t3(3), t3(4));
  out.push(log.join());
}
var text = out.join('\n'), hsh = 0;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
