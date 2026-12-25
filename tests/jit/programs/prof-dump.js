function hot(n) { var s = 0; for (var k = 0; k < 50; k++) s += (n * k) & 7; return s; }
