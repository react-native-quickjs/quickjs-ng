// Captured variables of functions made in numbers: written by compiled code, by the interpreter and by engine functions, before and after collections.
function check(a, b, w) { if (a !== b) throw Error(w + ": " + a + " instead of " + b); }
function box(v) { return { set: (x) => { v = x; }, get: () => v, push: (x) => { v = { next: v, x }; }, eval1: (x) => { const s = v; v = [x, s]; return v; } }; }
function two(o) { let a = o, b = { o }; const swap = () => { const t = a; a = b; b = t; }; return [swap, () => a, () => b]; }
function late(n) { let x; const get = () => x; if (n % 3 === 0) x = { n }; else if (n % 3 === 1) x = "s" + n; else x = n; return get; }
function deep(n) { let total = { v: 0 }; const add = (k) => { if (k > 0) { total = { v: total.v + k }; add(k - 1); } }; add(n); return () => total.v; }
function gen(n) { let last = { n: 0 }; function* g() { for (let i = 1; i <= n; i++) { last = { n: i }; yield () => last; } } return [g(), () => last]; }
function caught(n) { let r = { n }; const f = () => r; try { if (n % 5 === 0) throw { n }; r = { n: n + 1 }; } catch (e) { r = e; } return f; }
function sorted(a) { let n = { c: 0 }; a.sort((x, y) => { n = { c: n.c + 1 }; return x - y; }); return () => n.c; }
const kept = [];
for (let r = 0; r < 40000; r++) {
    const b = box({ r }); check(b.get().r, r, "first"); b.set({ r: r + 1 }); check(b.get().r, r + 1, "set"); b.push(r); check(b.get().next.r, r + 1, "push");
    b.eval1(5); check(b.get()[1].x, r, "eval1"); if (r % 64 === 0) kept.push([0, r, b]);
    const [s, x, y] = two({ r }); s(); check(x().o.r, r, "swap"); check(y().r, r, "swap2"); s(); check(x().r, r, "swap3"); if (r % 70 === 0) kept.push([1, r, s, x]);
    const l = late(r)(); check(r % 3 === 0 ? l.n : r % 3 === 1 ? l : l, r % 3 === 1 ? "s" + r : r, "late"); if (r % 90 === 0) kept.push([2, r, late(r)]);
    if (r % 10 === 0) check(deep(12)(), 78, "deep");
    if (r % 25 === 0) { const [g, last] = gen(4); let fs = [...g]; check(fs[0]().n, 4, "gen"); check(last().n, 4, "gen2"); if (r % 500 === 0) kept.push([3, r, fs[1]]); }
    check(caught(r)().n, r % 5 === 0 ? r : r + 1, "caught");
    if (r % 40 === 0) check(sorted([5, 3, 9, 1, 7, 2])() > 4, true, "sorted");
}
for (const k of kept) {
    if (k[0] === 0) { check(k[2].get()[1].x, k[1], "kept box"); k[2].set({ z: k[1] }); }
    else if (k[0] === 1) { k[2](); check(k[3]().o.r, k[1], "kept two"); }
    else if (k[0] === 2) { const v = k[2](); check(typeof v === "object" ? v.n : v, k[1] % 3 === 1 ? "s" + k[1] : k[1], "kept late"); }
    else check(k[2]().n, 4, "kept gen");
}
for (let r = 0; r < 20000; r++) box({ r });
for (const k of kept) if (k[0] === 0) check(k[2].get().z, k[1], "kept again");
(typeof print === "function" ? print : console.log)("ok");
