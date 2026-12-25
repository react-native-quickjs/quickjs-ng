var MODE = 0;
var P = function () {
  function build(stream, key, skip) {
  var r = key, out = [], s = null;
  var n = stream.length;
  for (var i = 0; i < n; i++) {
    var v = stream[i];
    out[i] = v ^ (r >> 8);
    r = ((v + r) * 52845 + 22719) & 65535;
    s = { a: i, b: [r] };
  }
  return out.slice(skip);
}
  this.outer = function (stream, extra) {
  var e = build(stream, 55665, 4);
  var t = 0;
  for (var i = 0; i < e.length; i += 9) {
    var data = e.slice(i, i + extra);
    var d1 = build(data, 4330, 2);
    t = (t + d1.length * 3 + (d1.length ? d1[0] : 0)) | 0;
  }
  return t + e.length;
  };
};
var pp = new P();
var h = 0, k, j;
for (k = 0; k < 60; k++) {
  var st = [];
  for (j = 0; j < 30000 + (k % 40); j++) st.push(MODE && (j % 997) == 996 ? String((j * 7 + k) & 255) : (j * 7 + k) & 255);
  h = (h * 31 + pp.outer(st, 20 + (k % 50))) | 0;
}
globalThis.result = h;
