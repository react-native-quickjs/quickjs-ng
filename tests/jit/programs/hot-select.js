function called(n) { return (n * 7) & 15; }
function looping() { var s = 0; for (var k = 0; k < 5000; k++) s += k & 3; return s; }
function rare(n) { var s = 0; for (var k = 0; k < 20; k++) s += n ^ k; return s; }
var t = 0;
for (var i = 0; i < 2000; i++) t += called(i);
t += looping();
for (var j = 0; j < 10; j++) t += rare(j);
