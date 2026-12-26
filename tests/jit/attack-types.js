// What is known of a value must not outlive code of the program that runs in between, nor an array of another kind.
const out = [];
function show(v) {
    if (typeof v === "number") return Object.is(v, -0) ? "-0" : String(v);
    if (typeof v === "string") return JSON.stringify(v);
    if (Array.isArray(v)) return "[" + Array.from({ length: Math.min(v.length, 40) }, (_, i) => i in v ? show(v[i]) : "").join() + "]" + v.length;
    if (ArrayBuffer.isView(v)) return v.constructor.name + "[" + Array.from({ length: v.length ?? 0 }, (_, i) => show(v[i])).join() + "]";
    if (v && typeof v === "object") return "{" + Object.keys(v).map((k) => k + ":" + show(v[k])).join() + "}";
    return String(v);
}
// Warms a new copy of the function with ordinary arguments, then gives it each of the others, and ordinary ones again in between.
function attack(name, make, warm, others) {
    for (let i = 0; i < others.length; i++) {
        const f = make();
        for (let k = 0; k < 120; k++) f(...warm());
        const res = [];
        for (let k = 0; k < 3; k++) {
            for (const args of [others[i](), warm()]) {
                try { res.push(show(f(...args)), show(args[0])); } catch (e) { res.push(e.name); }
            }
        }
        out.push(name + "#" + i + " " + res.join(" "));
    }
}
// a new function each time, with code of its own
const fresh = (f) => () => (0, eval)("(" + f + ")");

const P = (x, y) => ({ x, y });
const nop = () => 0;
attack("field after call", fresh((o, f) => { const a = o.x; f(o); return a + o.x + o.y; }), () => [P(1, 2), nop], [(o) => { o.x = "s"; }, (o) => { delete o.x; }, (o) => { o.x = 1.5; }, (o) => { Object.defineProperty(o, "x", { get: () => 9 }); }, (o) => { Object.setPrototypeOf(o, { z: 1 }); }, (o) => { o.y = null; }, (o) => { o.z = 1; o.x = 2147483647; }].map((f) => () => [P(1, 2), f]));
attack("field after valueOf", fresh((o, v) => { const a = o.x + v; return a + o.x; }), () => [P(1, 2), 3], [() => { const o = P(1, 2); return [o, { valueOf() { o.x = "s"; return 1; } }]; }, () => { const o = P(1, 2); return [o, { valueOf() { delete o.x; return 1; } }]; }]);
attack("field after compare", fresh((o, v) => { o.x = 1; const c = o < v; return [c, o.x]; }), () => [{ x: 1, valueOf: () => 1 }, 3], [() => { const o = { x: 1, valueOf() { o.x = "changed"; return 1; } }; return [o, 3]; }]);
attack("array kind after call", fresh((a, f) => { let s = a[0]; f(a); s += a[1]; a[2] = 5; return s + a[2] + a.length; }), () => [[1, 2, 3], nop], [(a) => { a[1] = 1.5; }, (a) => { a[1] = "s"; }, (a) => { delete a[1]; }, (a) => { a.length = 1; }, (a) => { a[100000] = 1; }, (a) => { Object.freeze(a); }, (a) => { a.__proto__ = { 1: 7 }; a.length = 0; }, (a) => { Object.defineProperty(a, 1, { get: () => 8 }); }].map((f) => () => [[1, 2, 3], f]));
attack("doubles", fresh((a, f) => { let s = a[0]; f(a); return s + a[1] + a[2]; }), () => [[1.5, 2.5, 3.5], nop], [(a) => { a[1] = {}; }, (a) => { a[1] = undefined; }, (a) => { a.pop(); }, (a) => { a[1] = NaN; }].map((f) => () => [[1.5, 2.5, 3.5], f]));
attack("map with a changing array", fresh((a, f) => a.map((x, i) => f(a, i) ?? x + 1)), () => [[1, 2, 3], () => undefined], [(a, i) => { a.length = 1; }, (a, i) => { a.push(1); }, (a, i) => { a[i + 1] = "s"; }, (a, i) => { a[2] = { valueOf: () => 40 }; }].map((f) => () => [[1, 2, 3], f]));
for (const m of ["forEach", "filter", "some", "every", "find", "findLast", "flatMap", "reduce", "reduceRight"])
    attack(m, fresh((0, eval)(`(a, f) => { let s = ""; const r = a.${m}((x, y) => { s += x + ","; f(a); return ${m === "every"}; }${m.startsWith("reduce") ? ', "0"' : ""}); return [s, r === undefined ? "u" : r, a.length]; }`)), () => [[1, 2, 3], nop], [(a) => { a.length = 1; }, (a) => { a.push("p"); if (a.length > 9) a.length = 9; }, (a) => { a.shift(); }, (a) => { a[1] = { toString: () => "t" }; }].map((f) => () => [[1, 2, 3], f]));
attack("sort", fresh((a, f) => { a.sort((x, y) => { f(a); return x - y; }); return a.length; }), () => [[3, 1, 2], nop], [(a) => { a.length = 0; }, (a) => { a.push(1); }, (a) => { a[0] = "z"; }, () => { throw new RangeError(); }].map((f) => () => [[3, 1, 2, 5, 4], f]));
class A { m() { return 1; } get g() { return 1; } } class B extends A { m() { return super.m() + 1; } }
attack("method replaced", () => { class A { m() { return 1; } } class B extends A { m() { return super.m() + 1; } } const o = new B(); return (f) => { let s = 0; for (let i = 0; i < 4; i++) { s = s * 10 + o.m(); if (i === 1) f(o, A, B); } return s; }; }, () => [nop], [(o, A) => { A.prototype.m = () => 5; }, (o, A, B) => { B.prototype.m = () => 6; }, (o) => { o.m = () => 7; }, (o, A, B) => { delete B.prototype.m; }, (o, A, B) => { Object.setPrototypeOf(B.prototype, { m: () => 8 }); }, (o) => { Object.setPrototypeOf(o, { m: () => 3 }); }].map((f) => () => [f]));
attack("getter", () => { const p = { get v() { return 1; } }; const o = Object.create(p); return (f) => { const a = o.v; f(o, p); return [a, o.v]; }; }, () => [nop], [(o, p) => { Object.defineProperty(p, "v", { value: "x", configurable: true }); }, (o) => { Object.defineProperty(o, "v", { value: 2, configurable: true }); }].map((f) => () => [f]));
attack("captured", () => (f) => { let x = 1; const set = (v) => { x = v; }; const a = x + 1; f(set); return [a, x + 1, typeof x]; }, () => [nop], ["s", 1.5, null, undefined, 1n, {}].map((v) => () => [(set) => set(v)]));
attack("object not made", fresh((a, f) => { const o = { a, b: { c: a } }; const t = o.b; if (a > 5) { f(o); return [o, t.c, o.b === t]; } o.b.c++; return o.b.c + o.a; }), () => [1, nop], [() => [9, nop], () => [9, (o) => { o.b.c = "w"; }], () => [9, (o) => { o.b = 0; }], () => ["9", nop], () => [2147483647, nop]]);
attack("array not made", fresh((a, f) => { const l = [a, a + 1, , "e"]; const [p, q, r = 5] = l; if (p > 5) { f(l); return [l, p, q, r]; } return p + q + r; }), () => [1, nop], [() => [9, nop], () => [9, (l) => { l.length = 1; }], () => ["z", nop], () => [NaN, nop], () => [1.5, nop]]);
attack("closure not made", fresh((a, f) => { let n = a; const g = () => n++; g(); if (n > 5) { f(g); return [n, g(), n]; } return n; }), () => [1, nop], [() => [9, nop], () => [9, (g) => { g(); g(); }], () => [2147483647, nop], () => ["7", nop]]);
attack("arguments alias", fresh(function (a, b) { arguments[0] = 7; b = 3; const s = [a, arguments[1], arguments.length]; if (typeof a !== "number") s.push(delete arguments[1]); return s; }), () => [1, 2], [() => [1], () => [], () => [1, 2, 3], () => ["x", 2]]);
attack("rest and spread", fresh((f, ...r) => { f(r); return [...r, r.length]; }), () => [nop, 1, 2], [() => [(r) => { r.length = 0; }, 1, 2], () => [(r) => { r[5] = 1; }, 1, 2], () => [nop], () => [(r) => { r.push(...r); }, 1, 2, 3]]);
attack("apply empties its list", fresh((l, f) => Math.max(...l) + f(...l) + f.apply(null, l)), () => [[1, 2, 3], (a, b, c) => a + b + c], [() => { const l = [{}, {}, {}, {}, {}, {}, {}, {}, {}, {}]; l.forEach((o, i) => { o.n = "n" + i; o.valueOf = () => { l.length = 0; return i; }; }); return [l, (...a) => a.length + (a[9]?.n ?? "")]; }, () => { const l = Array.from({ length: 300 }, (_, i) => ({ n: "v" + i })); return [l, (...a) => { l.length = 0; let s = 0; for (const x of a) s += x.n.length; return s; }]; }]);
attack("delete and add", fresh((o) => { o.x = 1; delete o.x; o.y = 2; o.x = 3; return Object.keys(o).join() + o.x + o.y; }), () => [{}], [() => [{ x: 0, y: 0, z: 0 }], () => [Object.freeze({ x: 1, y: 1 })], () => [[1]], () => [Object.create({ set x(v) { this.w = v; }, y: 5 })]]);
attack("try", fresh((o, f) => { let s = 0; try { s = 1; s += o.x; f(o); s += o.y.z; s = 9; } catch (e) { return [s, e.name]; } finally { o.x = s; } return s; }), () => [{ x: 1, y: { z: 1 } }, nop], [() => [{ x: 1 }, nop], () => [null, nop], () => [{ x: "q", y: { z: 1 } }, () => { throw new RangeError(); }]]);
attack("generator", fresh((n, f) => { function* g() { for (let i = 0; i < n; i++) { const r = yield i; if (r) f(r); } } let s = ""; const it = g(); for (const x of it) { s += x; if (x === 2) it.return(5); } return s; }), () => [2, nop], [() => [5, nop], () => ["4", nop], () => [NaN, nop]]);

console.log(out.join("\n"));
