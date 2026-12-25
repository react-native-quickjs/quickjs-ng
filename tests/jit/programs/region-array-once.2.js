var TRAIN = true; 
const N = 100, out = [];
function str(v) { return Object.is(v, -0) ? "-0" : v !== null && typeof v === "object" ? "{" + v.t + "}" : typeof v === "string" ? "'" + v + "'" : String(v); }
function show(x) {
    if (x === null || typeof x !== "object") return String(x);
    let s = x.length + ":"; for (let i = 0; i < x.length && i < 140; i++) s += (i in x ? str(x[i]) : "hole") + ","; return s;
}
function go(name, f, ...xs) { let r; try { r = f(); } catch (e) { r = e.name; } out.push(name + " " + str(r) + " " + xs.map(show).join(" | ")); }
function xor(x, n) { let h = 0; for (let i = 0; i < n; i++) h ^= x[i]; return h; }
function sum(x, n) { let h = 0.5; for (let i = 0; i < n; i++) h += x[i]; return h; }
function len(x) { let h = 0; for (let i = 0; i < x.length; i++) h = (h + x[i]) | 0; return h; }
function last(x, n) { let v = 0; for (let i = 0; i < n; i++) v = x[i]; return v; }
function mul(d, x, y, n) { for (let i = 0; i < n; i++) d[i] = x[i] * y[i]; }
function rot(d, n, k) { for (let i = 0; i < n; i++) d[i] = (d[i] + k) | 0; }
function put(d, n, k) { for (let i = 0; i < n; i++) d[i] = i ^ k; }
// a store of each pass may append to the array the loop reads
function grow(d, x, n) { let h = 0; for (let i = 0; i < n; i++) { h = (h + x[i]) | 0; d[i + 1] = h & 15; } return h; }
function back(d, x, n) { let h = 0; for (let i = n - 1; i >= 0; i--) { d[n - 1 - i] = x[i]; h = (h + x.length) | 0; } return h; }
const mk = (n, f) => { const a = []; for (let i = 0; i < n; i++) a.push(f(i)); return a; };
let I = mk(N, (i) => i * 7), J = mk(N, (i) => i + 0.25), K = mk(N, (i) => i / 3), D = mk(N, () => 0), G = mk(N + 1, () => 1), n = N, k = 0;
const calls = [
    ["xor", () => xor(I, n)], ["sum", () => sum(J, n)], ["len", () => len(I)], ["last", () => last(J, n)],
    ["mul", () => mul(D, J, K, n)], ["rot", () => rot(I, n, k)], ["put", () => put(D, n, k)], ["grow", () => grow(G, I, n)], ["back", () => back(D, J, n)],
];
for (let q = 0; q < 600; q++) for (const c of calls) c[1]();
function set(a, m) { I = a; J = a.slice ? a.slice() : a; K = a; D = mk(m, () => 3); G = mk(3, () => 1); n = m; }
function all(name) { for (const c of calls) go(name + "." + c[0], c[1], I, D, G); }
function odd() {
    all("plain");
    const gone = [];
    const kinds = {
        ints: () => mk(12, (i) => i), doubles: () => mk(12, (i) => i / 8 - 0.5), big: () => mk(12, (i) => 2147483640 + i), zero: () => mk(12, () => -0), nan: () => mk(12, () => NaN),
        strings: () => mk(12, (i) => "s" + i), objects: () => mk(12, (i) => ({ t: i, valueOf() { return this.t; } })), mixed: () => [1, "2", null, undefined, true, 2.5, { t: 7 }, 8, 9, 10, 11, 12],
        holes: () => [1, , 3, , 5, 6, 7, 8, 9, 10, 11, 12], short: () => [1, 2], empty: () => [], typed: () => new Float64Array([1, 2, 3, 4]), like: () => ({ length: 3, 0: 1, 1: 2, 2: 3 }),
        frozen: () => Object.freeze(mk(12, (i) => i)), sealed: () => Object.seal(mk(12, (i) => i)),
    };
    for (const name in kinds) for (const m of [12, 15, 0]) {
        k = 1; set(kinds[name](), m); all(name + m);
        // one array under two names, and one that takes the results over its own elements
        const a = kinds[name]();
        go(name + ".alias", () => mul(a, a, a, m), a); const b = kinds[name](); go(name + ".rot", () => rot(b, m, 5), b);
        const c = kinds[name](); go(name + ".put", () => put(c, m, 5), c);
        const d = kinds[name](); go(name + ".grow", () => grow(d, d, m), d); const e = kinds[name](); go(name + ".back", () => back(e, e, m), e);
    }
    // an array that grows many times while it is read, and one whose old elements are the last holders of their objects
    for (const m of [40, 400, 5000]) { const a = [1]; go("run" + m, () => grow(a, a, m)); go("len" + m, () => a.length); go("sum" + m, () => sum(a, m)); }
    const objs = mk(N, (i) => ({ t: i })), kept = objs.slice(0, 5); go("over", () => put(objs, N, 3), objs, kept);
    I = objs; objs.length = 10; go("cut", () => xor(I, N), I); objs.length = 0; go("cut0", () => len(I), I);
}
if (!TRAIN) odd();
globalThis.result = out.join("\n");
result;
