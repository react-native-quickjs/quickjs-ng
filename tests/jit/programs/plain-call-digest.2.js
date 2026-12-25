var hook = function (o, f) { if (f) o.v += 1000; };
var NS = { hook: function (o, f) { if (f) o.v += 70000; } };
var objs = [{ v: 1 }, { v: 2 }, { v: 3 }, { v: 4 }];
function a(n) { var s = 0, i, o; for (i = 0; i < n; i++) { o = objs[i & 3]; hook(o, i % 50 === 49); s = (s + o.v) | 0; } return s; }
function b(n) { var s = 0, i, o; for (i = 0; i < n; i++) { o = objs[i & 3]; NS.hook(o, i % 50 === 49); s = (s + o.v) | 0; } return s; }
var x = 0, y = 0, j;
for (j = 0; j < 400; j++) { x = (x + a(100)) | 0; y = (y + b(100)) | 0; }
globalThis.result = x * 3 + y;
print(x, y);
