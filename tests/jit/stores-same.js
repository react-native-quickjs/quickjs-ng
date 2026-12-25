// Objects brought up to date with one another: the same values, others, objects made in between, prototypes and getters among them.
const out = typeof print === "function" ? print : console.log;
function check(a, b, w) { if (a !== b) throw Error(w + ": " + String(a) + " instead of " + String(b)); }
function F(id) { this.id = id; this.a = null; this.b = null; this.c = null; this.d = null; this.s = "s" + id; this.n = 1.5; }
function copy(to, from) { to.a = from.a; to.b = from.b; to.c = from.c; to.d = from.d; to.s = from.s; to.n = from.n; return to; }
const x = new F(1), y = new F(2), kept = [];
for (let r = 0; r < 200000; r++) {
    if (r % 3 === 0) x.a = { r }; if (r % 5 === 0) x.b = [r, x.a]; if (r % 7 === 0) x.c = "t" + r; if (r % 11 === 0) x.d = null; if (r % 13 === 0) x.d = x.a; if (r % 17 === 0) x.n = r;
    copy(y, x); copy(y, x); copy(x, y); check(y.a, x.a, "a"); check(y.b, x.b, "b"); check(y.c, x.c, "c"); check(y.d, x.d, "d"); check(y.s, x.s, "s"); check(y.n, x.n, "n");
    if (r % 1000 === 0) { const z = copy(new F(r), y); kept.push([z, z.a.r, z.c, z.b[0]]); }
}
for (const [z, ar, c, b] of kept) { check(z.a.r, ar, "kept a"); check(z.c, c, "kept c"); check(z.b[0], b, "kept b"); }
const p = new F(3), child = Object.create(p); copy(p, x); check(child.a, x.a, "prototype"); let seen = 0;
const q = new F(4); Object.defineProperty(q, "b", { set(v) { seen++; }, get() { return "got"; } }); copy(q, x); check(seen, 1, "setter"); check(copy(new F(5), q).b, "got", "getter"); copy(p, q); check(child.b, "got", "prototype again");
const big = Array.from({ length: 1500 }, (_, i) => ({ i })); for (let r = 0; r < 3000; r++) { const n = 200 + r % 1300, s = big.slice(0, n), t = [...s], m = s.map(v => v); check(s[n - 1], big[n - 1], "slice"); check(t.length + m.length, 2 * n, "length"); check(m[n - 1].i, n - 1, "map"); s.push(t); if (r % 300 === 0) kept.push([s, n]); }
for (const k of kept) if (k.length === 2) { check(k[0].length, k[1] + 1, "kept length"); check(k[0][k[1] - 1], big[k[1] - 1], "kept last"); check(k[0][k[1]].length, k[1], "kept item"); }
out("ok");
