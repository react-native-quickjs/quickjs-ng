var TRAIN = false;
function f(x, y) { return ((x * y) | 0) + ((x / y) | 0) + ((x * 0.5 + y) >> 1) + ((x * y) >>> 0 | 0); }
function drive(n, s) {
  var i, h = 0, x, y;
  for (i = 0; i < n; i++) { x = (i * 2654435761) % 4294967296 + s; y = (i & 7) + 1.5; h = (h * 31 + f(x, y)) | 0; }
  return h;
}
var out = [], vals = [2147483648.5, -2147483649.5, 4294967296.7, 1e15 + 0.5, -1e15, 1e19, -1e19, 9.1e18, 8.9e18, NaN, Infinity, -Infinity, -0.5, 2147483647.9, -2147483648.9, 1e300], k;
out.push('train ' + drive(6000, 0));
if (!TRAIN) { out.push(drive(6000, 0)); out.push(drive(6000, 0.25)); out.push(drive(6000, -3e9)); for (k = 0; k < vals.length; k++) out.push(f(vals[k], 1.5) + ' ' + f(1.5, vals[k]) + ' ' + f(vals[k], 1)); }
var text = out.join('\n'), hsh = 0, i;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
globalThis.dump = text;
