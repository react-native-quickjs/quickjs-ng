const MODE_ = globalThis.MODE | 0;
const small = new Int32Array(64).fill(1), sd = new Int32Array(64), plain = Array.from({ length: 64 }, () => 1);
const N = MODE_ ? 200000 : 64, big = new Int32Array(N).fill(1), bd = new Int32Array(N), bp = Array.from({ length: N }, () => 1);
// two counted loops, one in the other, both bounded by the array
function nested(d, x, n) { let s = 0; for (let i = 0; i < n; i++) { d[i] = x[i]; for (let j = 0; j < n; j++) s = (s + x[j] * i) | 0; } return s; }
function nested3(d, x, n) { let s = 0; for (let i = 0; i < n; i++) { const a = x[i]; for (let j = 0; j < n; j++) s = (s + x[j] * a) | 0; d[i] = s; } return s; }
// a counted loop in an endless one
function around(d, x, n, k) { let s = 0; while (k !== 0) { for (let i = 0; i < n; i++) { d[i] = x[i]; } s = (s + d[0]) | 0; k = (k - 1) | 0; } return s; }
// the test is behind the body
function behind(x, k) { let s = 0; do { s = (s + x[k & 63]) | 0; k = (k - 1) | 0; } while (k !== 0); return s; }
function never(x, stop) { let s = 0, i = 0; do { s = (s + x[i & 63]) | 0; i = (i + 1) & 63; } while (i !== stop); return s; }
// the same in functions that are compiled into a loop of their caller
function sum(x, n) { let s = 0; for (let i = 0; i < n; i++) s = (s + x[i]) | 0; return s; }
function calls(x, n, m) { let s = 0; for (let i = 0; i < m; i++) s = (s + sum(x, n)) | 0; return s; }
function callsBehind(x, stop, m) { let s = 0; for (let i = 0; i < m; i++) s = (s + never(x, stop)) | 0; return s; }
let r = 0;
if (MODE_ === 0) for (let k = 0; k < 400; k++) {
    r += nested(sd, small, 64) + nested3(sd, small, 64) + nested(plain, plain, 64) + around(sd, small, 64, 4) + behind(small, 100) + never(small, 40) + calls(small, 64, 30) + calls(plain, 64, 30) + callsBehind(small, 40, 20);
}
if (MODE_ === 1) r = nested(bd, big, N);
if (MODE_ === 2) r = nested3(bd, big, N);
if (MODE_ === 3) r = nested(bp, bp, N);
if (MODE_ === 4) r = around(bd, big, N, -1);
if (MODE_ === 5) r = behind(small, -1);
if (MODE_ === 6) r = never(small, 64);
if (MODE_ === 7) r = calls(big, N, 1000000);
if (MODE_ === 8) r = calls(bp, N, 1000000);
if (MODE_ === 9) r = callsBehind(small, 64, 5);
globalThis.result = "ended " + r; result;
