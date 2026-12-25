var h = 0;
function mix(x) { h = (h * 31 + (x | 0) + 7) | 0; }
var T = Infinity;
function work(n) {
  var s = 0, i;
  for (i = 0; i < n; i++) {
    var o = i < T ? [i, i + 1, i + 2] : [i * 0.5, 'x', i];
    s += typeof o[1] === 'string' ? 7 : o[1] | 0;
    mix(s);
  }
  return s;
}
var out = [];
for (var k = 0; k < 3000; k += (k < 14 ? 1 : 97)) { h = 0; out.push(k + ':' + work(k) + ':' + h); }
var text = out.join(' '), hsh = 0, i;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
print(text);
