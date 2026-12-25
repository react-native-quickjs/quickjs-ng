// The index of a list with several spreads, after `+ 1` on it left compiled code: it can be a double that is a whole number.
function m3(x, a, b) { return [x, ...a, 0, ...b]; }
var s = 0, A = [1, 2, 3], B = [4, 5];
for (var i = 0; i < 20000; i++) { var r = m3(i & 1, A, B).join(); if (r !== (i & 1) + ",1,2,3,0,4,5") throw new Error(i + ": " + r); s += r.length; }
print(s);
