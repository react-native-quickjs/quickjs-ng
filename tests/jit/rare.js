// instructions the compiler has no form for: the interpreter runs them, and the code goes on at the next loop
function* inner(n) { let s = 0; for (let i = 0; i < n; i++) s += (yield i) || 0; return s; }
function* outer(n) { let t = 0; for (let k = 0; k < n; k++) { const r = yield* inner(k % 5); t += r + k; } return t; }
function drive(n) { const g = outer(n); let s = 0, x = g.next(); while (!x.done) { s += x.value; x = g.next(x.value * 2); } return s + ":" + x.value; }
console.log(drive(10), drive(20000));
function* early() { try { yield* (function* () { try { yield 1; yield 2; } finally { log.push("in"); } })(); } finally { log.push("out"); } } const log = [];
for (let i = 0; i < 300; i++) { log.length = 0; for (const x of early()) { if (i % 2) break; } } console.log(log.join());
function* thr() { let c = 0; for (let i = 0; i < 6000; i++) { try { yield* (function* () { yield i; if (i % 3 == 0) throw i; return 1; })(); c++; } catch (e) { c += e; } } return c; }
{ const g = thr(); let x, s = 0; while (!(x = g.next()).done) s += x.value; console.log(s, x.value); }
function* arrs(n) { for (let i = 0; i < n; i++) yield* [i, i + 1]; } { let s = 0; for (const v of arrs(20000)) s += v; console.log(s); }
function* rec(d) { if (d == 0) { yield 1; return; } yield* rec(d - 1); yield d; yield* rec(d - 1); } { let s = 0; for (let i = 0; i < 40; i++) for (const v of rec(8)) s += v; console.log(s); }
const F = new Function("o", "n", "let s = 0, a = 1; for (let i = 0; i < n; i++) { with (o) { s += x; y = i + a; a = x; } for (let j = 0; j < 3; j++) s += j; } return s + ',' + o.y + ',' + a;");
console.log(F({ x: 2, y: 0 }, 20000), F({ x: 2, y: 0, a: 7 }, 20000));
const G = new Function("n", "var s = 0; for (var i = 0; i < n; i++) { zz = i; s += zz; } return s;"); console.log(G(20000)); delete globalThis.zz;
const E = new Function("n", "var s = 0, q = 1; eval('var h = () => q++'); for (var i = 0; i < n; i++) { h(); s += q; } return s;"); console.log(E(20000));
class K { constructor() { this.v = 0; } get p() { return this.v; } set p(x) { this.v = x; } } class L extends K { up(n) { for (let i = 0; i < n; i++) { super.p = super.p + i; for (let j = 0; j < 2; j++) this.v++; } return this.v; } } console.log(new L().up(20000));
function comp(n) { let s = 0; for (let i = 0; i < n; i++) { const k = "m" + (i & 3); class C { [k]() { return i; } static [k + "s"]() { return 1; } } s += new C()[k]() + C[k + "s"](); for (let j = 0; j < 2; j++) s += j; } return s; } console.log(comp(6000));
(async () => {
    async function* ag(n) { for (let i = 0; i < n; i++) { yield i; } } async function* star(n) { yield* ag(n); yield* [1, 2]; }
    async function sum(n) { let s = 0; for await (const v of star(n)) { s += v; for (let j = 0; j < 2; j++) s += j; } return s; } let t = 0; for (let i = 0; i < 40; i++) t += await sum(100); console.log(t);
    async function many(n) { let s = 0; for (let i = 0; i < n; i++) { for await (const v of [i, Promise.resolve(1)]) s += v; } return s; } console.log(await many(3000));
})();
