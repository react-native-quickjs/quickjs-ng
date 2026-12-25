/* Arrays that grow by a store or push, shrink by pop, have holes, and bit operations on what is no number. */
const P = (...a) => print(a.map(String).join(" "));
function fill(n) { const e = []; for (let b = 0; b < n; b++) e[b] = b & 1 ? { b } : b; return e; }
function push(e, n) { for (let i = 0; i < n; i++) e.push(i & 3 ? "s" + i : i); return e.length; }
function pop(e) { let n = 0, v; while ((v = e.pop()) !== undefined) n += typeof v === "object" ? v.b : typeof v === "string" ? v.length : v; return n; }
let h = 0; for (let i = 0; i < 3000; i++) { const e = fill(i & 31); h = (h * 31 + push(e, i & 7) + pop(e) + e.length) | 0; } P(h);
const frozen = Object.freeze([1, 2]), sealed = Object.preventExtensions([1]), ro = [1, 2]; Object.defineProperty(ro, "length", { writable: false });
class Sub extends Array { } const sub = new Sub(), long = [1]; long.length = 5; const like = { length: 1 };
function set(a, i, v) { "use strict"; try { a[i] = v; return a.length; } catch (e) { return e.name; } }
function add(a, v) { try { return a.push(v); } catch (e) { return e.name; } }
function take(a) { try { return String(a.pop()) + a.length; } catch (e) { return e.name; } }
for (let i = 0; i < 2000; i++) { const a = []; set(a, 0, i); add(a, i); take(a); }
P(set(frozen, 2, 1), set(sealed, 1, 1), set(ro, 2, 1), set(sub, 0, 1), set(long, 1, 7), long.join(), set(long, 5, 1), add(frozen, 1), add(sealed, 1), add(ro, 3), add(sub, 2), sub.length);
P(take(frozen), take(sealed), sealed.length, take(ro), ro.length, take(sub), take([]), take([, ,]), take(long));
function table(n) { const t = new Array(n); let c = 0; for (let i = 0; i < n * 3; i++) { const k = (i * 7) % n; const o = t[k]; if (!o) c++; t[k] = { o: o ? o.d + 1 : 0, d: i }; } let u = 0; for (let i = 0; i < n; i++) if (t[i]) u += t[i].o; for (const k in t) c++; return c * 1000 + (u % 1000) + t.length; }
for (let i = 0; i < 300; i++) h = (h * 7 + table(16 + (i & 31))) | 0; P(h);
const bits = (a, b) => [a ^ b, a & b, a | b, a << 1, b >> 1, a >>> 28].join();
let seen = ""; const vals = [1, undefined, null, true, false, 3.7, -4294967297.5, 1e20, NaN];
for (let i = 0; i < 3000; i++) { const r = bits(vals[i % 9], vals[(i * 5) % 7]); if (i > 2990) seen += r + ";"; } P(seen);
for (const v of ["12", {}, [5], { valueOf() { return 9; } }]) P(bits(v, 3)); try { bits(3n, 1); } catch (e) { P(e.name); } P(5n ^ 1n);
function past(a) { let x = 1; for (let i = 0; i < 8; i++) x = x ^ a[i]; return x; } for (let i = 0; i < 3000; i++) h ^= past([i, 2, 3]); P(h);
Array.prototype[3] = 77; P(past([1, 2]), table(8)); function hole(a, i) { return a[i]; } P(hole([1, , 3], 1), hole([1], 3)); delete Array.prototype[3];
let sets = 0; Object.defineProperty(Object.prototype, 6, { set(v) { sets++; }, get() { return 5; }, configurable: true });
P(set([], 6, 1), hole([], 6), sets); { const q = new Array(9); for (let i = 0; i < 9; i++) set(q, i, i); P(q.join(), sets); } delete Object.prototype[6];
/* Compiled for arrays whose prototypes have no elements, then Array.prototype gets one in place. */
function rd(a, i) { return a[i]; }
for (let i = 0; i < 9000; i++) { h ^= past([i, 2, 3]); h ^= rd([1, 2], i & 3); } P(h);
Array.prototype[3] = 77; P(past([1, 2]), rd([1, 2], 3), rd([1], 3), rd([1, , 2], 1)); Array.prototype.length = 0; P(past([1, 2]), rd([1, 2], 3));
