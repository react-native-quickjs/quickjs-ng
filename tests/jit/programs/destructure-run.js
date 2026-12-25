var TRAIN = false;
function f(n) { var s = 0, i, x, arr; for (i = 0; i < n; i++) { arr = [i, [i + 1, 7], i + 2]; [x, arr] = arr; s = (s + x + arr[0]) | 0; } return s; }
function g(n) { var s = 0, i, x, y, a; for (i = 0; i < n; i++) { a = [{ v: i }, i * 2, 3]; [a, x, y] = a; s = (s + a.v + x + y) | 0; } return s; }
function h(n) { var s = 0, i, x, a; for (i = 0; i < n; i++) { a = [i, 1.5, "q"]; [x, a, s] = a; } return [x, a, s].join(); }
print(f(TRAIN ? 300 : 3000), g(TRAIN ? 300 : 3000), h(TRAIN ? 300 : 3000));
