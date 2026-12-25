var TRAIN = true; 
function h1(h, c) { h ^= 0x9e3779b9; h = (h ^ (h >>> 15)) * 0x85ebca6b | 0; return (h & 0xfffffff0) ^ (c | 0xdeadbeef) ^ (c << 4294967299) ^ (h >> 4294967297) ^ (c & -2147483649); }
function drive(n, big) {
  var i, h = 7, c;
  for (i = 0; i < n; i++) { c = big ? (i * 2654435761) | 0 : i & 255; h = (h * 31 + h1(h, c)) | 0; }
  return h;
}
var out = [];
out.push('train ' + drive(6000, false));
if (!TRAIN) { out.push(drive(6000, false)); out.push(drive(6000, true)); out.push(h1(-2147483648, 2147483647)); out.push(h1(2147483647, -1)); }
var text = out.join('\n'), hsh = 0, i;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
globalThis.dump = text;
