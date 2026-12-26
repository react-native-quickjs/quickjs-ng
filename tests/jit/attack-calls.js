// Lists handed to calls as they are, constructors entered as compiled code, callbacks built into what calls them, `in` on arrays: each while what
// they work on is changed or freed under them.
const collect = globalThis.gc ?? (() => {});
const out = [];
let sink, turn = 0;
function churn() { sink = []; for (let i = 0; i < 10; i++) sink.push({ n: "wrong" }, ["wrong", i], "wrong" + i); if (++turn % 500 === 0) collect(); }
const show = (v) => typeof v === "function" ? "f" : v && typeof v === "object" ? (Array.isArray(v) ? "[" + v.length + ":" + v.slice(0, 6).map(show).join() + (v.length > 6 ? ".." + show(v.at(-1)) : "") + "]" : v.n !== undefined ? "n" + v.n : "{" + Object.keys(v).join() + "}") : typeof v === "string" ? v.slice(0, 40) : Object.is(v, -0) ? "-0" : String(v);
const objs = (n) => Array.from({ length: n }, (_, i) => ({ n: "v" + i })), texts = (n) => Array.from({ length: n }, (_, i) => "a text of some length " + i);
const fresh = (f) => (0, eval)("(" + f + ")");
function run(name, make, warm, hard) {
    for (const [i, h] of hard.entries()) {
        const f = make(), res = [];
        for (let k = 0; k < 80; k++) f(...warm());
        for (let k = 0; k < 4; k++) for (const a of [h(), warm()]) { try { res.push(show(f(...a))); } catch (e) { res.push(e.name); } }
        out.push(name + "#" + i + " " + res.join(" "));
    }
}
// ---- spreads and apply: the callee empties, grows, sorts or reallocates the array its arguments came from
const sum = (...a) => { let s = 0; for (const x of a) s += x?.n?.length ?? 1; return s + a.length; };
const named = (l, how) => (a, b, c, d) => { how(l); churn(); return [a, b, c, d]; };
const all = (l, how) => (...r) => { how(l); churn(); return sum(...r) + show(r.at(-1)); };
const args = (l, how) => function (a) { how(l); churn(); let s = ""; for (let i = 0; i < arguments.length; i += 7) s += show(arguments[i]); return s + show(a); };
const hows = { keep() {}, empty(l) { l.length = 0; }, grow(l) { for (let i = 0; i < 600; i++) l.push({ n: "new" }); }, over(l) { l.fill(null); }, shift(l) { while (l.length) l.shift(); }, sort(l) { l.reverse(); l.splice(0, 3); }, throws(l) { l.length = 0; churn(); throw new RangeError(); } };
const forms = { spread: (f, l) => f(...l), method: (f, l) => ({ f }).f(...l), before: (f, l) => f(1, ...l), after: (f, l) => f(...l, 2), twice: (f, l) => f(...l, ...l), apply: (f, l) => f.apply(null, l), reflect: (f, l) => Reflect.apply(f, null, l), bound: (f, l) => f.bind(null, 0)(...l), passed: (f, l) => (function () { return f.apply(this, arguments); })(...l) };
for (const [fn, form] of Object.entries(forms)) for (const [cn, callee] of Object.entries({ named, all, args }))
    run(fn + " " + cn, () => fresh(form), () => { const l = objs(4); return [callee(l, hows.keep), l]; },
        [0, 1, 9, 512, 513].flatMap((n) => Object.values(hows).map((h) => () => { const l = objs(n); return [callee(l, h), l]; })));
for (const [bn, builtin] of Object.entries({ max: Math.max, char: String.fromCharCode, array: Array, of: (...a) => Array.of(...a), concat: (...a) => [].concat(...a), push: (...a) => { const t = []; return t.push(...a), t; } }))
    run("builtin " + bn, () => fresh((f, l) => f(...l)), () => [builtin, [1, 2, 3]], [0, 1, 9, 511, 512, 513, 5000].map((n) => () => { const l = Array.from({ length: n }, (_, i) => ({ n: "o" + i, valueOf() { l.length = 0; churn(); return 65 + i % 20; } })); return [builtin, l]; }));
// lists that are not plain: holes, accessors, longer or shorter `length`, another kind, a changed iterator
const odd = [() => [, 1, , 2], () => [1.5, 2.5, NaN], () => { const l = [1, 2, 3]; Object.defineProperty(l, 1, { get() { l.length = 1; churn(); return "got"; } }); return l; }, () => { const l = objs(3); l.length = 6; return l; }, () => Object.freeze([1, 2, 3]), () => new Proxy([1, 2, 3], {}), () => { const l = [1, 2, 3]; l[Symbol.iterator] = function* () { yield "own"; }; return l; },
    () => new Set([1, 2]), () => "ab\ud83d\ude00", () => Int8Array.of(1, 2, 3), () => { const l = [1, 2, 3]; Object.setPrototypeOf(l, null); return l; }, () => null, () => 5, () => { const l = [1, 2]; l.x = 1; return l; }, () => (function () { return arguments; })(1, 2, 3)];
for (const [fn, form] of Object.entries(forms)) run("odd list " + fn, () => fresh(form), () => [(...a) => a.length, [1, 2, 3]], odd.map((o) => () => [(...a) => a, o()]));
run("append to itself", () => fresh((a, b) => { const r = [...a, 1, ...b, ...a]; r.push(...r); return r; }), () => [[1, 2], [3]], [0, 1, 7, 8, 63, 64, 65, 2000].map((n) => () => [objs(n), texts(n)]));
run("append, source changes", () => fresh((a, f) => { const r = []; for (let i = 0; i < 3; i++) { r.push(...a); f(a); } return [...r, ...a, r.length]; }), () => [[1, 2], () => {}], Object.values(hows).map((h) => () => [objs(20), h]));
// ---- constructors
class Base { constructor(a, b) { this.a = a; this.t = new.target; if (typeof b === "function") b(this); } }
function Old(a, b) { this.a = a; this.t = new.target; if (typeof b === "function") return b(this); }
const bases = { Base, Old, Ret: class { constructor(a, b) { if (b) return b(this) ?? this; } }, Priv: class { #p; constructor(a, b) { this.#p = a; this.g = () => this.#p; b?.(this); } }, Fld: class { x = churn(); y = { n: "fy" }; constructor(a, b) { this.a = a; b?.(this); } } };
const acts = [() => {}, () => { churn(); return { n: "other" }; }, () => 5, () => { throw new TypeError(); }, (t) => { Object.freeze(t); }, (t) => { t.a = null; churn(); }, () => null, (t) => { Object.setPrototypeOf(t, null); churn(); }];
for (const [n, B] of Object.entries(bases)) {
    const ways = { plain: (B, a, b) => new B(a, b), spread: (B, a, b) => new B(...[a, b, ...[1, 2, 3]]), many: (B, a, b) => new B(a, b, ...Array(600).fill(a)), derived: (B, a, b) => new (class D extends B { constructor(a, b) { super(a, b); this.d = a; } })(a, b), implicit: (B, a, b) => new (class D extends B { z = 1; })(a, b),
        list: (B, a, b) => new (class D extends B { constructor(...r) { super(...r); this.r = r.length; } })(a, b, 3), reflect: (B, a, b) => Reflect.construct(B, [a, b], Array), noThis: (B, a, b) => new (class D extends B { constructor(a, b) { if (a.n === "skip") return; super(a, b); } })(a, b), twice: (B, a, b) => new (class D extends B { constructor(a, b) { super(a); if (a.n !== "w") super(a, b); } })(a, b) };
    for (const [wn, w] of Object.entries(ways)) run("new " + n + " " + wn, () => { const g = fresh(w); return (...x) => { const o = g(...x); return [show(o), show(o.a), o.t?.name, Object.getPrototypeOf(o)?.constructor?.name]; }; }, () => [B, { n: "w" }, undefined],
        [...acts.map((f) => () => [B, { n: "h" }, f]), () => [B, { n: "skip" }], () => [undefined, 1], () => [() => {}, 1], () => [class extends B { constructor() { return {}; } }, 1], () => [B.bind(null, { n: "b" }), 1], () => [new Proxy(B, { get(t, k) { churn(); return t[k]; } }), { n: "p" }]]);
}
// ---- callbacks that are built into the function that calls them
const each = (l, f) => { for (let i = 0; i < l.length; i++) f(l[i], i, l); }, walk = (node, visit) => { visit(node); if (node.kids) for (const k of node.kids) walk(k, visit); };
const tree = (d) => ({ n: "t" + d, kids: d ? [tree(d - 1), tree(d - 1)] : null });
run("walk", () => { const w = fresh((node, visit) => { const go = (x) => { visit(x); if (x.kids) for (const k of x.kids) go(k); }; go(node); return node; }); return (t, f) => { let s = ""; w(t, (x) => { s += x.n; f(x); }); return s; }; }, () => [tree(3), () => {}],
    [(x) => { x.kids = null; churn(); }, (x) => { if (x.kids) x.kids.length = 1; churn(); }, (x) => { x.kids = [{ n: "leaf" }]; churn(); }, () => { throw new RangeError(); }, (x) => { if (x.kids) x.kids[1] = "text"; churn(); }].map((f) => () => [tree(3), f]));
for (const m of ["forEach", "map", "filter", "some", "every", "find", "findIndex", "findLast", "flatMap", "reduce", "reduceRight", "sort"])
    run("callback " + m, () => (0, eval)(`(l, f) => { let c = 0; const r = l.${m}((a, b) => { c++; const t = f(l, a, b); return t; }${m.startsWith("reduce") ? ", 0" : ""}); return [c, r, l.length]; }`), () => [[3, 1, 2], (l, a, b) => m === "sort" ? a - b : a > 1],
        [(l) => { l.length = 0; churn(); }, (l, a) => { l.length = 1; churn(); return a; }, (l, a) => { if (l.length < 30) l.push({ n: "p" }); return a; }, (l, a) => { l.shift(); churn(); return a; }, () => { throw new TypeError(); }, (l, a) => { l[2] = undefined; delete l[1]; churn(); return show(a); }, (l, a, b) => { l.fill("z"); churn(); return [a, b]; }].map((f) => () => [objs(9), f]));
run("callbacks change", () => fresh((l, f, g) => { let s = 0; for (let k = 0; k < 3; k++) { l.forEach(k === 1 ? g : f); s += l.length; } return s; }), () => [[1, 2], () => {}, () => {}], [() => { const l = objs(3); return [l, () => {}, (x) => { l.pop(); churn(); }]; }, () => [[1, 2], () => {}, null], () => [[1, 2], Math.abs, String]]);
// ---- `in`, then the read
const guarded = (a, i, f) => { let s = ""; for (let k = 0; k < 6; k++) { const j = i + k; if (j in a) { f(a, j); s += a[j] + ","; } else s += "-"; } return s; };
const ar = () => [1, 2, 3, 4, 5, 6, 7, 8], ty = () => Int16Array.of(1, 2, 3, 4, 5, 6, 7, 8), hol = () => [1, , 3, , 5, , 7, 8];
for (const [kn, k] of [["array", ar], ["holes", hol], ["typed", ty], ["args", () => (function () { return arguments; })(1, 2, 3, 4, 5, 6)]])
    run("in " + kn, () => fresh(guarded), () => [k(), 0, () => {}], [...[-1, 0.5, 2 ** 31 - 3, 2 ** 32 - 3, NaN, -0, "1", 5].map((i) => () => [k(), i, () => {}]), ...[(a) => { if (Array.isArray(a)) { a.length = 1; churn(); } else a.buffer?.transfer(); }, (a, j) => { if (!ArrayBuffer.isView(a)) delete a[j]; }, (a, j) => { a[j] = 1.5; }].map((f) => () => [k(), 0, f]),
        () => { const a = k(); if (!ArrayBuffer.isView(a)) { delete a[2]; Object.setPrototypeOf(a, { __proto__: Array.prototype, get 2() { delete a[3]; churn(); return "up"; } }); } return [a, 0, () => {}]; }, () => { const a = k(); if (!ArrayBuffer.isView(a)) { delete a[1]; Object.setPrototypeOf(a, new Proxy({}, { has(t, p) { churn(); return p === "1"; }, get(t, p) { return "px" + String(p); } })); } return [a, 0, () => {}]; }, () => ["text", 0, () => {}], () => [null, 0, () => {}]]);
Array.prototype[1] = "on the prototype";
run("in, element on the prototype", () => fresh(guarded), () => [ar(), 0, () => {}], [() => [hol(), 0, () => {}], () => [[], 0, () => {}]]);
delete Array.prototype[1];
console.log(out.join("\n"));
