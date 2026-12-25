function churn() {
  var junk = [];
  for (var j = 0; j < 200; j++) junk.push({ j: j, s: 's' + j, a: [j, j + 1], b: [j, 2] });
  return junk.length;
}
function f(rounds, which) {
  var m = new Map();
  for (var i = 0; i < 6; i++) m.set('k' + i, { v: i });
  var h = 0;
  for (var r = 0; r < rounds; r++) {
    var a;
    if (which == 0) a = Array.from(m);
    else if (which == 1) a = [...m];
    else if (which == 2) a = Array.from(m.entries());
    else if (which == 3) a = Array.from(new Map(m));
    else if (which == 4) { a = []; for (var e of m) a.push(e); }
    else if (which == 5) a = Array.from(m, function (x) { return x; });
    else a = Array.from(m.entries()).map(function (x) { return x; });
    h = (h + churn()) | 0;
    for (var k = 0; k < a.length; k++) h = (h + a[k][1].v + a[k][0].length) | 0;
  }
  return h;
}
var out = [];
for (var w = 0; w < 7; w++) out.push(f(30000, w));
globalThis.result = out.join(',').length + out.reduce(function (s, x) { return (s + x) | 0; }, 0);
