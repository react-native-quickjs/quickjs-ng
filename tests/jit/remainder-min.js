// the remainder of the smallest integer by -1 is -0, whose quotient does not fit in an integer
var mod = (a, b) => (a | 0) % (b | 0), modi = (a, b) => ((a | 0) % (b | 0)) | 0, div = (a, b) => (a | 0) / (b | 0) | 0, N = -2147483648, out = [];
for (var i = 0; i < 2000; i++) { mod(6 + i, 4); modi(6 + i, 4); div(6 + i, 1); }
for (i = 0; i < 3; i++) out.push(Object.is(mod(N, -1), -0), modi(N, -1), modi(N, 3), modi(N, N), modi(2147483647, -1), modi(N, -3), div(N, -1), div(N, 1), modi(-7, 7));
(typeof print === "function" ? print : console.log)(out.join());
