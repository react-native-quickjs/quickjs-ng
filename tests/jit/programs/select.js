function alpha(n) { var s = 0; for (var k = 0; k < 500; k++) s += (n * k) & 7; return s; }
function beta(n) { var s = 0; for (var k = 0; k < 500; k++) s += (n ^ k) & 5; return s; }
var t = 0; for (var i = 0; i < 2000; i++) t += alpha(i) + beta(i);
