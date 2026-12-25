function leaf0(a, b) { return (b === undefined ? 1 : 2) + (a & 3); }
function leaf1(a, b) { return (b === undefined ? 10 : 20) + (a & 1); }
function leaf2(a, b) { return (b === undefined ? 100 : 200) + (a & 7); }
function leaf3(a, b) { return (b === undefined ? 1000 : 2000) + (a & 15); }
function leaf4(a, b) { return (b === undefined ? 5 : 6) + (a & 31); }
var leaves = [leaf0, leaf1, leaf2, leaf3, leaf4];
function make() {
  var K = leaf0;
  function setK(g) { K = g; }
  function mid(x) { return K(x) | 0; }
  function outer(x) { return mid(x) + 1; }
  return { setK: setK, outer: outer };
}

var M = make();
function step(m, i) { m.setK(leaves[i % 5]); return m.outer(i) + 1; }
function each(i) { return step(M, i); }

function run() {
  var idx = [];
  for (var i = 0; i < 1000; i++) idx.push(i);
  var s = 0;
  for (var r = 0; r < 50; r++) {
    var out = idx.map(each);
    for (var j = 0; j < out.length; j++) s += out[j];
  }
  return s;
}

print(run());
