// loops whose indices move by any constant, and ints carried as doubles
function hash(a) { let h = 7; for (const x of a) h = (Math.imul(h, 31) + (x * 1000 | 0)) | 0; return h; }
function up(src, out, n, at, k0) { let i = at, j = 0, prev = src[0] & 255, a = 0.25, s = 0; for (let t = 0; t < n; t++) { const c = src[j] & 255; s = c * a + prev * k0 + s * 0.5; prev = c; out[i] = s; out[i + 1] = c; out[i + 2] = j; i += 4; j++; } return i + prev; }
function down(src, out, n, at) { let i = at, prev = 3, s = 0; for (let t = n - 1; t >= 0; t--) { s = s * 0.5 + prev * 0.125; prev = src[t]; out[i] = s; out[i - 1] = prev; i -= 3; } return i * 1000 + prev; }
function part(a, stop) { let i = 1, s = 0; for (let t = 0; t < 100; t++) { if (t === stop) break; s += a[i]; i += 5; } return s; }
const src = new Int32Array(64), out = new Float32Array(300), plain = [];
for (let i = 0; i < 64; i++) src[i] = Math.imul(i, 2654435761) >>> 3; for (let i = 0; i < 300; i++) plain.push(i * 3 % 17);
let r = [];
for (let k = 0; k < 400; k++) { r.push(up(src, out, 20 + k % 40, k % 3, 0.5), down(src, out, 30 + k % 20, 150 + k % 8), part(plain, 40 + k % 19)); }
// past the ends, in every direction
for (const [n, at] of [[64, 0], [64, 60], [64, 200], [80, 0], [3, -2], [3, 299], [0, 5]]) r.push(up(src, out, n, at, 0.5), down(src, out, n, at));
r.push(part(plain, 61), part(plain, 60), part(plain, 99));
// the carried int is looked at after leaving in the middle
function seen(a, f) { let prev = 7, s = 0; for (let i = 0; i < a.length; i++) { s += prev * 1.5; const c = a[i] | 0; s += c * 0.25; prev = c; if (i === f) return [prev, typeof prev, Object.is(prev, c), 1 / prev, prev | 0]; } return [prev, s]; }
const z = [1, 2, 0, 4, 0, 6, 7, 8]; for (let k = 0; k < 3000; k++) seen(z, 20); for (let k = 0; k < 9; k++) print(seen(z, k).join());
print(hash(r.map(x => x === x ? x : -5)), hash(out), r.slice(-20).join());
// the same with the test at the end of the loop, which runs once at least
function endup(a, i, n, by3) { let t = 0, s = 0; do { s += a[i] + a[i + 1]; i += 3; t++; } while (t < n); return s + i; }
function enddown(a, i, n) { let t = n, s = 0; do { s += a[i] - a[i - 2]; a[i] = s & 15; i -= 4; t--; } while (t > 0); return s + i; }
const w = []; const da = Float64Array.from(plain);
for (let k = 0; k < 500; k++) w.push(endup(plain, k % 5, 20 + k % 70), enddown(plain, 299 - k % 5, 20 + k % 50), endup(da, k % 5, k % 90), enddown(da, 299 - k % 7, k % 60));
for (const [i, n] of [[0, 100], [0, 99], [298, 1], [299, 1], [299, 0], [-1, 0], [-1, 1], [1, -5], [297, 2], [2, 0], [1, 1], [0, 1]]) w.push(endup(plain, i, n), endup(da, i, n), enddown(plain, i, n), enddown(da, i, n));
print(hash(w), w.slice(-48).join(), hash(plain), hash(da));
// a loop the function comes to after it was compiled, with another kind of array
function late(k, a, b) { let s = 0; for (let i = 0; i < 3000; i++) s = s + i & 0xffff; if (k > 1) for (let i = 0; i < a.length; i++) for (let j = 0; j < 40; j++) s += a[i] * b[j % b.length]; return s; }
const wl = []; for (let k = 0; k < 6; k++) wl.push(late(k, k & 1 ? out : src, k % 3 ? da : plain)); print(wl.join());
// a negative index is the name of an ordinary property
{ const p = [1, 2, 3, 4]; function g(a, i) { return a[i]; } let c = 0; for (let k = 0; k < 40000; k++) c += g(p, k % 6 - 1) | 0; print(c, g(p, -1)); p[-1] = 7; print(g(p, -1), g(p, 9)); p["10"] = 1; print(g(p, 10), g(p, 9), g(p, -1)); }
