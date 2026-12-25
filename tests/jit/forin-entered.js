/* for-in loops whose compiled code is entered inside the loop, where the iterator is in the frame */
const big = {}; for (let i = 0; i < 40; i++) big["k" + i] = i;
function outer(o) { let n = ""; for (const k in o) { n += k; for (let i = 0; i < 400; i++); n += ";"; } return n; }
for (let i = 0; i < 5; i++) print(outer(big));
function keys(o) { let s = ""; for (const k in o) s += k + ","; return s; }
let n = 0; for (const k in big) { for (let i = 0; i < 400; i++) n += keys({ a: 1 }).length; } print(n);
function change(o) { let s = ""; for (const k in o) { s += k; for (let i = 0; i < 300; i++); if (k === "a") delete o.b; if (k === "c") o.z = 1; } return s; }
for (let i = 0; i < 20; i++) n = change({ a: 1, b: 2, c: 3, d: 4 }); print(n);
const t = new Array(9); t[2] = 1; t[5] = 2; t.x = 1; for (let i = 0; i < 5; i++) n = outer(t); print(n);
class A { constructor() { this.x = 1; } } A.prototype.y = 2; for (let i = 0; i < 5; i++) n = outer(new A()); print(n);
print(outer(null) + "|" + outer(5) + "|" + outer("ab"));
