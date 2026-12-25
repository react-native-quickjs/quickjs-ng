var TRAIN = false;
function tag(v) {
  if (typeof v === "object" && v !== null) {
    if (v.$$typeof === 7) return 3;
    return Array.isArray(v) ? v.length + (v.kind === undefined ? 100 : v.kind) : 1;
  }
  return 0;
}
function run(n, vals) {
  var h = 0, i;
  for (i = 0; i < n; i++) h = (h * 31 + tag(vals[i % vals.length])) | 0;
  return h;
}
var vals = [[1, 2], { x: 1 }, { $$typeof: 7 }, "s", null, [3], { y: 2 }];
var out = ['train ' + run(6000, vals)];
if (!TRAIN) {
  out.push(run(6000, vals));
  Array.prototype.kind = 5;
  out.push(run(900, vals));
  delete Array.prototype.kind;
  out.push(run(900, vals));
  Object.prototype.$$typeof = 7;
  out.push(run(900, vals));
  delete Object.prototype.$$typeof;
  var a = [9]; a.$$typeof = 7;
  out.push(run(900, [a, [1, 2], { x: 1 }]));
  out.push(run(900, vals));
}
var text = out.join('\n'), hsh = 0, i;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
print(text);
