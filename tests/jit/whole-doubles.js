/* Counters and indices that come as doubles with a whole value, as fractions, as -0, NaN and at the ends of the int range. */
function mul(a, w, i, j, c, n) { while (--n >= 0) { const l = a[i++] & 0x3fff, m = l * 3 + w[j] + c; c = m >> 14; w[j++] = m & 0xfffffff; } return c; }
const half = x => x / 2; let h = 0;
const A = []; for (let i = 0; i < 40; i++) A.push(i * 1237);
for (let r = 0; r < 3000; r++) { const w = new Array(40).fill(r); h = (h + mul(A, w, half(4), half(6), half(8), r % 3 ? 30 : half(60)) + w[7]) | 0; }
print(h);
function up(x, n) { let s = 0; for (let i = 0; i < n; i++) { x++; s += 1 / x; } return [x, s]; }
for (const x of [0.5, 5, -0, NaN, 2147483640, -2147483648, 1e300, half(9), half(-20), "7", null, 3n])
    { let r; for (let i = 0; i < 700; i++) try { r = up(typeof x === "number" && i < 650 ? half(8) : x, 12); } catch (e) { r = e.name; } print(String(r)); }
function neg(x) { let y = x; for (let i = 0; i < 5; i++) { y--; if (y < 0) y = -y; } return Object.is(y, -0) ? "-0" : y; }
let out = []; for (let i = 0; i < 4000; i++) { const v = neg(i % 7 ? half(i & 62) : i > 3900 ? 0.25 : 1); if (i > 3990) out.push(v); } print(out.join());
function over(a, i, v) { const t = a[i]; a[i] = v; return typeof t === "number" ? t + 1 : t; }
const B = [1, 2, 3, 4], keep = { x: 1 }; let seen = 0;
for (let i = 0; i < 5000; i++) { const k = i & 3, r = over(B, k, i > 4000 && i % 9 === 0 ? { o: i } : i > 4500 && i % 11 === 0 ? "s" + i : i); seen = (seen * 7 + (typeof r === "number" ? r : r.o || r.length)) | 0; }
print(seen, B.map(x => typeof x === "object" ? x.o : x).join());
function two(a, i) { a[i] = a[i] + 1; a[i] = a[i] * 2; const t = a[i]; a[i] = keep; a[i] = t; return a[i]; }
const C = [0, 0, 0]; for (let i = 0; i < 3000; i++) { C[i % 3] = i; seen = (seen + two(C, i % 3)) | 0; } print(seen, C.join(), keep.x);
