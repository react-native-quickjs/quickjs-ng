// Sums, products, comparisons and == of numbers with null, undefined and booleans, and the kinds that come later.
var log = typeof print === "function" ? print : console.log;
var odd = [null, true, false, undefined, 0, 1, -0, 2.5, NaN, Infinity, -1, 4294967296], late = ["1", "", "x", { valueOf() { return 1; } }, [], [1]], h = 7;
function put(x) { h = (h * 31 + (typeof x === "number" ? (x !== x ? 5 : 1 / x === -Infinity ? 9 : Math.floor(x * 8) % 1000003) : String(x).length * 77)) | 0; }
var ops = [(a, b) => a + b, (a, b) => a - b, (a, b) => a * b, (a, b) => a / b, (a, b) => a % b, (a, b) => a ** b, (a, b) => a < b, (a, b) => a >= b, (a, b) => a == b, (a, b) => a != b, (a, b) => a === b,
  a => a == true, a => false == a, a => a != false, a => a == null, a => a + null, a => a + undefined, a => a * true, a => null < a, a => a > undefined, a => +a, a => -a, a => ~a, a => a == 0, a => a == 1, a => !(a == true), (a, b) => a == !b, (a, b) => (a > 1) == b,
  (a, b) => a | b, (a, b) => { a++; b--; return a + b; }, (a, b) => (a == b ? 1 : 2) + (a < b ? 4 : 8)];
function walk(f, xs, ys, n) { for (var k = 0; k < n; k++) for (var i = 0; i < xs.length; i++) for (var j = 0; j < ys.length; j++) put(f(xs[i], ys[j])); }
for (var f of ops) { walk(f, odd, odd, 40); var mid = h; walk(f, late, odd, 3); walk(f, odd, late, 3); walk(f, odd, odd, 10); log(mid, h); }
var smis = [], nums = []; for (var i = 0; i < 300; i++) { smis.push(i % 3); nums.push(i / 2); }
function eqf(a) { var n = 0; for (var i = 0; i < a.length; i++) { if (a[i] == false) n++; if (a[i] == true) n += 1000; } return n; }
for (var k = 0, s = 0; k < 200; k++) s += eqf(smis) + eqf(nums); smis[5] = "0"; smis[6] = null; nums[7] = undefined; log(s, eqf(smis), eqf(nums));
function tot(a) { var t = 0; for (var i = 0; i < 400; i++) t += a[i]; return t; } for (k = 0; k < 200; k++) s = tot(nums); log(s); function cnt(m, ks) { for (var k of ks) m[k] = m[k] + 1; return m; } for (k = 0; k < 100; k++) s = cnt({ a: null, b: true, c: undefined }, "abcab"); log(JSON.stringify(s));
