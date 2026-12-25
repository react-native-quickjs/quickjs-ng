var keep = [];
function mk(i) { var a = [4, 5, 6]; a[0] = i; return a; }
function k_array_const(n) {
  var i, h = 0, a, b, c;
  for (i = 0; i < n; i++) {
    a = [1, 2, 3];
    b = [0.5, 2.5];
    c = mk(i & 7);
    a[1] = a[1] + (i & 3);
    h = (h + a[0] + a[1] + a[2] + b[0] * 2 + b[1] * 2 + c[0] + c[1] + a.length) | 0;
    if ((i & 1023) === 1023) keep.push(a);

  }
  return h + keep.length;
}
var r = [k_array_const(30000), k_array_const(30000)];

var text = r.map(String).join(','), hsh = 0, j;
for (j = 0; j < text.length; j++) hsh = (hsh * 31 + text.charCodeAt(j)) | 0;
globalThis.result = hsh;
print(text);
