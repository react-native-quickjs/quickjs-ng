// numbers written over numbers, products whose sign of zero does or does not matter
function hash(a) { let h = 7; for (const x of a) h = (Math.imul(h, 31) + (x * 1000 | 0)) | 0; return h; }
function acc(a, b, n, d) { let s = 0; for (let i = 0; i < n; i++) { const v = a[i]; a[i] = (v * b[i] & 0xffff) + i; const w = b[i]; b[i] = w + d; s += a[i] + b[i]; } return s; }
function twins(a, b, i, j) { const x = a[i]; b[j] = 0.5; a[i] = (x | 0) + 1; return a[i] + b[j]; }
function twins2(a, b, i, j) { const x = a[i] | 0, y = b[j]; b[j] = y + 0.25; a[i] = x + 1; return a[i] + b[j]; }
function neg0(x, y) { return 1 / (x * y); }
function sums(x, y, z) { const p = x * y; return Object.is(p + z, -0); }
function both(x, y, z, w) { return Object.is(x * y + z * w, -0); }
function diff(x, y, z) { return Object.is(x * y - z, -0); }
function am(xl, xh, a, i, n, c) { let j = 0; while (--n >= 0) { let l = a[i] & 0x3fff, h = a[i++] >> 14; const m = xh * l + h * xl; l = xl * l + ((m & 0x3fff) << 14) + a[j] + c; c = (l >> 28) + (m >> 14) + xh * h; a[j++] = l & 0xfffffff; } return c; }
const r = [];
const A = Array.from({ length: 60 }, (_, i) => i * 7 % 13), B = Array.from({ length: 60 }, (_, i) => i - 20), C = B.slice();
for (let k = 0; k < 600; k++) r.push(acc(A, B, 60, k % 3 - 1), twins2(C, C, k % 60, 3), twins2(C, A, k % 60, k % 7));
for (let k = 0; k < 400; k++) { r.push(neg0(k % 5 + 1, k + 1), sums(k % 4, 3, 1) ? 1 : 0, both(k % 3, 5, 2, k % 7) ? 1 : 0, diff(k % 3, 4, 1) ? 1 : 0); }
for (const [x, y] of [[-1, 0], [0, -5], [0, 5], [3, -2]]) r.push(neg0(x, y), sums(x, y, 0) ? 1 : 0, sums(x, y, -0) ? 1 : 0, both(x, y, y, x) ? 1 : 0, both(x, y, 1, 0) ? 1 : 0, diff(x, y, 0) ? 1 : 0);
const D = [1, 2, 3, 4], E = [5, 6, 7, 8]; for (let k = 0; k < 900; k++) r.push(twins(D, E, k & 3, k * 3 & 3)); r.push(twins(D, D, 1, 1), twins(D, D, 1, 1), twins(D, D, 2, 3));
const F = Array.from({ length: 40 }, (_, i) => Math.imul(i + 3, 2654435761) & 0xfffffff);
for (let k = 0; k < 500; k++) { r.push(am(k * 31 & 0x3fff, k * 77 & 0x3fff, F, k % 9, 30, k)); if (k % 50 === 0) F[k % 40] = -k; }
for (let k = 0; k < 20; k++) r.push(am(0x3fff * (k + 1), -0x3fff * k, F, 0, 40, 0));
F[7] = -0; F[9] = 0.5; F[11] = "12"; for (let k = 0; k < 20; k++) r.push(am(-k, k - 5, F, 0, 40, 0));
print(hash(r), hash(A), hash(B), hash(C), D.join(), E.join(), F.slice(0, 12).join(), r.slice(-6).join());
