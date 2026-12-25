var TRAIN = false;
function mix(a, b, c, k) { return (a * 31 + b - c * 7 + k - 12345 + a * -3) | 0; }
function mix2(a, b, c) { return ((a + b + c) * 65599 + (a - b)) | 0; }
function hash(s) {
  s = ((s + 0x7ed55d16) + (s << 12)) & 0xffffffff; s = ((s ^ 0xc761c23c) ^ (s >>> 19)) & 0xffffffff;
  s = ((s + 0xd3a2646c) ^ (s << 9)) & 0xffffffff; s = ((s + 0xfd7046c5) + (s << 3)) & 0xffffffff;
  return ((s - 0xb55a4f09) ^ (s >>> 16)) & 0xffffffff;
}
function scale(s) { return (s * 4194303 + 0xc761c23c) | 0; }
function far(s) { return (s * 0x9e3779b1 + 1) | 0; }
function frac(s) { return (s * 3 + 4294967295.5) | 0; }
function neg(s) { return (s - 0xffffffff - 0xfffffffe) ^ (s * -0) ^ (s + 9007199254740991); }
function hashes(n, big) {
  var i, h = 0, s;
  for (i = 0; i < n; i++) { s = big ? (i & 1 ? 2147483647 - i : -2147483648 + i) : i - 3000; h = (h * 31 + hash(s) + scale(s)) | 0; h ^= far(s) ^ frac(s) ^ neg(s); }
  return h;
}
function drive(n, big) {
  var i, h = 0, a, b, c;
  for (i = 0; i < n; i++) {
    a = big ? (i * 2654435761) | 0 : i; b = big ? 2147483647 - i : i * 3; c = big ? -2147483648 + i : 5 - i;
    h = (h * 31 + mix(a, b, c, i) + mix2(a, b, c)) | 0;
  }
  return h;
}
var out = [];
out.push('train ' + drive(6000, false) + ' ' + hashes(6000, false));
if (!TRAIN) { out.push(hashes(6000, false), hashes(6000, true)); [0, -1, 1, 2147483647, -2147483648].forEach(function (v) { out.push(hash(v), scale(v), far(v), frac(v), neg(v)); });
  out.push(drive(6000, false)); out.push(drive(6000, true)); out.push(mix(2147483647, 2147483647, -2147483648, 2147483647)); out.push(mix2(-2147483648, -2147483648, -2147483648)); }
var text = out.join('\n'), hsh = 0, i;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
globalThis.dump = text;
