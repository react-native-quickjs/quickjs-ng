// Freeing: wide and deep trees, arrays of objects and of arrays, values shared by several of the freed ones, mixed kinds, and weak references to them.
const out = [];
let shared = { s: "kept" };
function tree(d, w) { const o = { v: d, name: "n" + d, sh: shared, kids: [] }; if (d > 0) for (let i = 0; i < w; i++) o.kids.push(tree(d - 1, w)); return o; }
function chain(n) { let h = null; for (let i = 0; i < n; i++) h = i % 3 ? { next: h, d: i * 0.5 } : [h, "x" + i, i]; return h; }
function wide(n, f) { const a = []; for (let i = 0; i < n; i++) a.push(f(i)); return a; }
let keep = null, sum = 0;
for (let r = 0; r < 9; r++) {
    let t = tree(5, 3), c = chain(4000), w = wide(3000, i => i & 1 ? { i, up: [i, { q: i }] } : [[i], { a: "s" + i }]);
    let m = wide(200, i => wide(100, j => ({ i, j, t: r % 2 ? null : shared })));
    let x = wide(500, i => i % 5 === 0 ? () => i : i % 5 === 1 ? new Map([[i, { i }]]) : i % 5 === 2 ? /a/ : i % 5 === 3 ? Symbol("k" + i) : { get g() { return i; } });
    const y = { z: 1 }, many = wide(300, i => ({ y, i }));
    if (r % 7 === 0) keep = [t.kids[1], w[17], m[3][4], many[5].y, x[4]];
    sum += t.kids.length + w.length + m.length + x.length + many.length + (c ? 1 : 0);
    t = c = w = m = x = null;
}
out.push(sum, keep[0].name, JSON.stringify(keep[1]), keep[2].j, keep[3].z, keep[4].g, shared.s, keep[0].kids[0].kids[2].sh === shared);
const targets = wide(50, i => ({ i })), refs = targets.map(o => new WeakRef(o)), held = refs[3].deref();
out.push(held.i, new WeakMap([[held, 5]]).get(held));
class A { constructor(n) { this.n = n; this.l = n > 0 ? new A(n - 1) : null; this.r = n > 0 ? [new A(n - 1), n] : []; } count() { return 1 + (this.l ? this.l.count() + this.r[0].count() : 0); } }
let cnt = 0; for (let i = 0; i < 60; i++) cnt += new A(i % 9).count();
out.push(cnt);
{ let a = []; for (let i = 0; i < 100000; i++) a[i] = [a[i - 1] && i % 100 ? a[i - 1] : 0]; const b = a[99999]; a = null; let n = 0; for (let q = b; Array.isArray(q); q = q[0]) n++; out.push(n); }
console.log(out.join("\n"));
