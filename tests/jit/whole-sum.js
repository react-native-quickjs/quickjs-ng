// sums, differences and products with what Math.floor and its like give: ints, whole doubles, -0, fractions and NaN
function same(a, b, w) { if (!Object.is(a, b)) throw Error(w + ": " + a + " for " + b); }
function up(o, n) { var d = Math.floor(n / 28); o.t = o.k + d + 1; return o.t; }
function down(o, n) { var d = Math.ceil(n / 28); o.t = o.k - d; return o.t; }
function times(n, m) { return Math.trunc(n) * m; }
function neg(n) { return Math.ceil(n) + -0; }
function most(a, b) { return Math.max(a, b) + 1; }
function big(n) { return Math.floor(n) + 2147483000; }
function use(o, a) { var i = 2 * o.t, s = 0; while (--i >= 0) s = (s + a[i]) | 0; return s; }
var a = [], o = { t: 0, k: 3 }, i, s = 0;
for (i = 0; i < 64; i++) a[i] = i;
for (i = 0; i < 30000; i++) {
    same(up(o, 28 + (i & 255)), 5 + ((i & 255) / 28 | 0), "up"); s = (s + use(o, a)) | 0;
    same(down(o, 28 * (i & 3)), 3 - (i & 3), "down");
    same(times(i + 0.5, 3), i * 3, "times");
    same(most(i, 7), (i > 7 ? i : 7) + 1, "most");
    same(big(i % 600), i % 600 + 2147483000, "big");
    same(neg(i), i, "neg");
}
for (i = 0; i < 300; i++) {
    same(up(o, NaN), NaN, "up NaN"); same(up(o, 28 * 2 ** 40), 2 ** 40 + 4, "up big"); same(up(o, -Infinity), -Infinity, "up inf");
    same(times(-0.5, 3), -0, "times -0"); same(times(0.5, -3), -0, "times 0 * -3"); same(neg(-0.5), -0, "neg -0");
    same(most(1.5, 0.5), 2.5, "most 1.5"); same(big(5000), 2147488000, "big over"); same(down(o, 28), 2, "down again");
    o.k = 0.5; same(up(o, 28), 2.5, "up half"); o.k = "x"; same(up(o, 28), "x11", "up text"); o.k = 3;
}
print("whole-sum ok");
