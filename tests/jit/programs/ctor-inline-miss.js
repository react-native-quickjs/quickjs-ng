var TRAIN = false;
function V3(x, y, z) { this.x = x || 0; this.y = y || 0; this.z = z || 0; }
function drive(n, mod) {
  var i, h = 0, v;
  for (i = 0; i < n; i++) {
    v = new V3(1 + (i % mod), 2, 3);
    h = (h * 31 + v.x + v.y + v.z) | 0;
  }
  return h;
}
var out = [], i;
out.push('train ' + drive(6000, 5));
if (!TRAIN) {
  out.push(drive(6000, 5));
  out.push('zero ' + drive(6000, 1) + ' ' + (function () { var s = 0, k; for (k = 0; k < 4000; k++) { var v = new V3(k & 3, k & 1, 0); s = (s * 7 + v.x + v.y + v.z) | 0; } return s; })());
  out.push(JSON.stringify(new V3(0, undefined, null)) + JSON.stringify(new V3('', NaN, false)));
  out.push(drive(500, 3));
}
var text = out.join('\n'), hsh = 0;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
globalThis.dump = text;
