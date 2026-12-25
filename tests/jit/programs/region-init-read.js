let gets = 0;
function target(f, q, a) { q.pending = a; f.lanes = (f.lanes + a) | 0; return f.lanes; }
var hook = function () { };
function loop(n) {
  var f = { lanes: 3 }, q = { pending: 0 }, h = 0;
  for (var i = 0; i < n; i++) { var d = target.bind(null, f, q); h = (h * 31 + d(i & 7)) | 0; }
  return (h + q.pending) | 0;
}
hook();
var t = 0;
for (var k = 0; k < 60; k++) t = (t + loop(3000)) | 0;
print(t + ":" + gets);
