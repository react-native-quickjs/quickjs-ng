function f1(x) { return x + 1; }
function f2(x) { return x * 3; }
function f3(x) { return (x | 0) - 2; }
var s = 0;
for (var i = 0; i < 2000; i++) s = (s + f1(i) + f2(i) + f3(i)) | 0;
print("stale", s);
