/* Loops with a test that comes out the same in every turn: values used behind them, several ways out, nested loops, exits in the middle. */
class M { constructor(n) { this.d = []; for (let i = 0; i < n; i++) { const r = []; for (let j = 0; j < n; j++) r.push(i * 1.5 + j * 0.25); this.d.push(r); } } get(i, j) { return this.d[i][j]; } }
class T { constructor(m) { this.m = m; } get(i, j) { return this.m.get(j, i); } }
class N { constructor(k) { this.k = k; } get(i, j) { return i * this.k + j; } }
function row(a, i, n) { let s = 0, last = -1; for (let k = 0; k < n; k++) { const v = a.get(i, k); s += v; last = v; } return s * 1000 + last; }
function flag(xs, up, stop) { let s = 0, i = 0, seen = null; for (; i < xs.length; i++) { const x = xs[i]; if (up) s = s + x.v | 0; else { s = s ^ x.w; seen = x; } if (x.v === stop) break; } return [s, i, seen && seen.v].join(':'); }
function two(xs, a, b) { let s = 0, t = 0; for (let i = 0; i < xs.length; i++) { if (a) s += xs[i].v; else s -= xs[i].w; if (b) t = t * 3 + xs[i].v | 0; else t = t + i | 0; if (a) t ^= 1; } return s + ':' + t; }
function find(xs, neg, k) { for (let i = 0; i < xs.length; i++) { const v = neg ? -xs[i].v : xs[i].v; if (v === k) return i; } return -1; }
function nest(m, u, n) { let t = 0; for (let i = 0; i < n; i++) { let q = 0; for (let j = 0; j < n; j++) q += u ? m.get(i, j) : m.get(j, i) * 2; t += q; if (u && t > 1e6) t -= 1e6; } return t; }
function grow(xs, copy) { const out = []; for (let i = 0; i < xs.length; i++) { if (copy) out.push({ v: xs[i].v, w: i }); else out.push(xs[i]); } return out.length + ':' + out[out.length - 1].w; }
function guarded(xs, o, n) { let s = 0; for (let i = 0; i < n; i++) { try { if (o) s += o.a[i & 3].x; else s += xs[i].v; } catch (e) { s += 7; } } return s; }
const m = new M(24), t = new T(m), k = new N(3), all = [m, t, k], xs = [];
for (let i = 0; i < 50; i++) xs.push({ v: i * 7 % 31, w: i });
let h = 0;
const mix = (v) => { const s = String(v); for (let i = 0; i < s.length; i++) h = (h * 31 + s.charCodeAt(i)) | 0; };
for (let r = 0; r < 6000; r++) {
    mix(row(all[r % 3], r % 24, 24)); mix(flag(xs, r & 1, r % 40)); mix(two(xs, r & 1, r & 2)); mix(find(xs, r & 1, r % 60 - 30));
    if (r % 8 === 0) { mix(nest(all[r % 3], r & 8, 12)); mix(grow(xs, r & 16)); mix(guarded(xs, r & 32 ? null : { a: [{ x: 1 }, { x: 2.5 }, null, { x: 3 }] }, 20)); }
}
console.log(h);
/* what every turn needs is missing: the array of one row, an element, the object itself */
m.d[3] = null; let e1 = 0; for (let r = 0; r < 300; r++) try { mix(row(m, r % 5, 24)); } catch (e) { e1++; }
m.d[3] = [1, 2]; for (let r = 0; r < 300; r++) mix(row(r & 1 ? m : t, r % 5, 6));
m.d = { 0: [5], 1: [6, 7], length: 2 }; for (let r = 0; r < 300; r++) mix(row(m, r % 2, 1));
console.log(h, e1);
/* no turn at all: nothing of it may be looked at */
let z = 0; for (let r = 0; r < 3000; r++) { z += row(r & 1 ? null : m, 0, 0); z += two([], r & 1, r & 2).length; } console.log(z);
