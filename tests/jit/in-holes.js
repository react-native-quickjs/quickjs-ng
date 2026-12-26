// `k in a` for arrays with holes, shorter and longer ones, typed arrays, and prototypes that get elements later.
function count(a, from, to) { let n = 0; for (let i = from; i < to; ++i) if (i in a) ++n; return n; }
function has(a, k) { return k in a; }
function pick(a, k) { return k in a ? a[k] : "none"; }
const holey = [1, , 3, , 5, undefined, null], sparse = new Array(100), packed = [1, 2, 3], u8 = new Uint8Array(5), f64 = new Float64Array(3), empty = [];
sparse[7] = 1; sparse[50] = undefined;
const all = [holey, sparse, packed, u8, f64, empty], out = new Set();
for (let round = 0; round < 300; round++)
    out.add(all.map((a) => [count(a, 0, 120), has(a, 1), has(a, 1.5), has(a, 5), pick(a, 1), pick(a, 0)].join()).join(" "));
print(out.size, [...out][0]);
function one(a) { const f = new Function("a", "let n = 0; for (let i = 0; i < 120; ++i) if (i in a) ++n; return n;"); let r; for (let i = 0; i < 300; i++) r = f(a); return f; }
const fs = all.map(one);
print(fs.map((f, i) => f(all[i])).join());
print(fs.map((f, i) => f(all[(i + 1) % all.length])).join());
for (const a of all) print(has(a, -1), has(a, -0), has(a, 4294967295), has(a, 2 ** 31), has(a, "1"), has(a, "x"), has(a, "length"));
holey[-1] = 1;
print(count(holey, -3, 3), has(holey, -1));
Array.prototype[1] = "p";
print(fs.map((f, i) => f(all[i])).join(), pick(holey, 1), pick(empty, 1), pick(u8, 9));
delete Array.prototype[1];
Object.prototype[3] = "q";
print(fs.map((f, i) => f(all[i])).join(), pick(holey, 3), pick(f64, 3));
delete Object.prototype[3];
print(fs.map((f, i) => f(all[i])).join());
try { has(1, 1); } catch (e) { print(e instanceof TypeError); }
const buf = new ArrayBuffer(8, { maxByteLength: 16 }), view = new Uint8Array(buf);
let r = []; for (const n of [8, 16, 2, 0]) { buf.resize(n); r.push(count(view, 0, 20)); }
print(r.join());
