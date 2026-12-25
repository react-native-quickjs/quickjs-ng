function target(f, q, a) { q.pending = a; f.lanes = (f.lanes + a) | 0; return f.lanes; }
var hook = function (i) { };
function loop(n) {
  var f = { lanes: 3 }, q = { pending: 0 }, i, h = 0, d;
  for (i = 0; i < n; i++) {
    d = target.bind(null, f, q);
    hook(i);
    h = (h * 31 + d(i & 7)) | 0;
  }
  return (h + q.pending) | 0;
}
function keep(f, q) { return target.bind(null, f, q); }
var out = [], t = 0, i;
for (i = 0; i < 60; i++) t = (t + loop(3000)) | 0;
var kept = keep({ lanes: 1 }, { pending: 0 });
out.push('train ' + t + ' ' + kept(2) + ' ' + kept(3, 4));
var text = out.join('\n'), hsh = 0;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
globalThis.dump = text;
