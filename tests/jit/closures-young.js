// Function objects made in numbers by compiled code: dropped, kept, in cycles with their variables, changed, and with a prototype made late.
function check(a, b, w) { if (a !== b) throw Error(w + ": " + a + " instead of " + b); }
function adder(a, b) { let s = a; return function add(x) { s += x; return s + b; }; }
function arrows(n) { let t = 0; for (let i = 0; i < n; i++) { const f = () => i + n; t += f(); } return t; }
function self(n) { let o = { n }; const f = () => (o.n > 0 ? (o.n--, f()) : g()); const g = () => (f.k = 1, o.n); return f; }
function chain(n) { let f = null; for (let i = 0; i < n; i++) { const p = f; f = () => (p ? p() + 1 : 0); } return f; }
function Maker(v) { return function K(w) { this.v = v; this.w = w; }; }
function bump(c) { return { up: () => ++c, down: () => --c, get: () => c }; }
const kept = [];
let sum = 0;
for (let r = 0; r < 60000; r++) {
    const f = adder(r, 1); f(1); check(f(2), r + 4, "adder");
    if (r % 50 === 0) kept.push([r, f]);
    if (r % 97 === 0) { f.tag = r; f.other = { r }; kept.push([r, f]); }
    const o = bump(r); o.up(); o.up(); o.down(); check(o.get(), r + 1, "bump");
    if (r % 300 === 0) kept.push([r, o.get]), kept.push([r, o.up]);
    if (r % 40 === 0) {
        const K = Maker(r), k = new K(3); check(k.v + k.w, r + 3, "Maker"); check(k.constructor, K, "constructor"); check(K.prototype.constructor, K, "prototype");
        check(Object.getOwnPropertyNames(K).sort().join(), "arguments,caller,length,name,prototype".split(",").filter((x) => K.hasOwnProperty(x)).join(), "names");
        if (r % 400 === 0) kept.push([r, K]);
    }
    if (r % 11 === 0) check(self(4)(), 0, "self");
    if (r % 101 === 0) check(chain(20)(), 19, "chain");
    if (r % 7 === 0) sum += arrows(5);
    if (r % 13 === 0) { const w = new WeakRef(adder(1, 2)); check(typeof w.deref(), "function", "weak"); }
    if (r % 17 === 0) { const g = adder(1, 2); g.x = 1; delete g.name; check(g.name, "", "deleted name"); Object.defineProperty(g, "length", { value: 9 }); check(g.length, 9, "length"); }
}
for (const [r, f] of kept) {
    if (f.name === "add") { check(f(0), r + 4, "kept adder"); if (f.other) check(f.other.r, r, "kept other"); }
    else if (f.name === "K") check(new f(1).v, r, "kept K");
    else check(typeof f(), "number", "kept arrow");
}
check(sum > 0, true, "sum");
const m = new Map(); for (let i = 0; i < 3000; i++) { const f = adder(i, i); m.set(f, i); } for (const [f, i] of m) check(f(1), 2 * i + 1, "map");
(typeof print === "function" ? print : console.log)("ok");
