function run(n) { var s = 0, i, x; for (i = 0; i < n; i++) { for (x of [1, 2, 3]) { s += x; if (x === 2) break; } } return s; }
var out = [run(50)], calls = 0;
var IterProto = Object.getPrototypeOf(Object.getPrototypeOf([][Symbol.iterator]()));
IterProto.return = function () { calls++; return {}; };
out.push(run(50), calls);
delete IterProto.return;
out.push(run(50), calls);
print(out.join(","));
