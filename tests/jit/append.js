let log = [];
function app(n) { const a = []; for (let i = 0; i < n; i++) a[i] = i & 1 ? "s" + (i & 7) : { i }; return a; }
function app2(n) { const a = []; for (let i = 0; i < n; i++) a[a.length] = i * 0.5; return a; }
function psh(n) { const a = []; let s = 0; for (let i = 0; i < n; i++) s += a.push([i]); return [s, a]; }
function stk(n) { const st = []; let s = 0; for (let i = 0; i < n; i++) { st.push(i); st.push({ v: i }); const o = st.pop(); s += o.v; if (i & 1) s += st.pop(); } return [s, st.length, st.pop(), st.length]; }
function push1(a, v) { return a.push(v); }
function pop1(a) { return a.pop(); }
function set1(a, i, v) { a[i] = v; }
for (let i = 0; i < 300; i++) { const x = app(200); if (i == 299) log.push(x.length, JSON.stringify(x[198]), x[199], JSON.stringify(x.slice(0, 5))); }
for (let i = 0; i < 300; i++) { const x = app2(200); if (i == 299) log.push(x.length, x[199]); }
for (let i = 0; i < 300; i++) { const x = psh(200); if (i == 299) log.push(x[0], x[1].length, JSON.stringify(x[1].slice(190))); }
for (let i = 0; i < 300; i++) { const x = stk(200); if (i == 299) log.push(...x); }
const plain = []; for (let i = 0; i < 20000; i++) { push1(plain, { i }); set1(plain, plain.length, i); if (i % 3 == 0) pop1(plain); }
log.push(plain.length, plain[plain.length - 1]);
function tri(f) { try { return String(f()); } catch (e) { return e.name; } }
// not plain ones, one after another through the same code
const fro = Object.freeze([1, 2]); log.push(tri(() => push1(fro, 3)), tri(() => pop1(fro)), tri(() => set1(fro, 2, 1)), fro.length);
const ne = Object.preventExtensions([1, 2]); log.push(tri(() => push1(ne, 3)), tri(() => set1(ne, 2, 1)), ne.length, tri(() => pop1(ne)), ne.length);
const ro = [1, 2]; Object.defineProperty(ro, "length", { writable: false }); log.push(tri(() => push1(ro, 3)), tri(() => set1(ro, 2, 1)), tri(() => pop1(ro)), ro.length);
class A2 extends Array { } const sub = new A2(); log.push(push1(sub, 5), push1(sub, 6), pop1(sub), sub.length, sub instanceof A2);
const holey = [1, , 3]; log.push(pop1(holey), pop1(holey), holey.length); const lng = []; lng.length = 5; log.push(push1(lng, 1), lng.length, JSON.stringify(lng), pop1(lng), pop1(lng), lng.length);
const emp = []; log.push(pop1(emp), emp.length); const like = { length: 2, push: Array.prototype.push, pop: Array.prototype.pop }; log.push(push1(like, "x"), like.length, pop1(like), like.length);
const wp = [1]; wp.extra = 1; log.push(push1(wp, 2), wp.length, pop1(wp), wp.extra);
const pr = [1, 2], ch = Object.create(pr); log.push(push1(pr, 9), ch[2], ch.length, pop1(pr), ch[2]);
let seen = 0; Object.defineProperty(Array.prototype, 3, { set(v) { seen = v; }, get() { return "G"; }, configurable: true });
const t3 = [0, 1, 2]; set1(t3, 3, "through"); log.push(seen, t3.length, tri(() => push1([0, 1, 2], 7)), t3[3]); delete Array.prototype[3];
for (let i = 0; i < 3000; i++) { const b = [0, 1, 2]; push1(b, i); set1(b, 4, i); if (b.length != 5 || pop1(b) !== i) log.push("bad"); }
console.log(log.join("|"));
