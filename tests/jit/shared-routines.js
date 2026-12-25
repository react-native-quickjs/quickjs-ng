// Property writes, truth tests and `===` whose code is shared by a whole file (saved.sh runs this with all of them shared): all kinds of values, with few
// and with many values alive around them.
let bad = 0, n = 0;
function check(got, want, what) { n++; if (got !== want && bad++ < 9) print("differs:", what, got, want); }
const obj = {}, sym = Symbol("a"), long = "a name that is long enough".slice(2), rope = "left part of a rope, " + Math.min(1, 2) + long;
const values = [0, 1, -1, 2 ** 31, 1.5, -0, NaN, Infinity, true, false, null, undefined, "", "a", "ab", "\u4e00", "a\u4e00".slice(0, 1), "xaby".slice(1, 3), long, long + "", rope,
    obj, {}, [], () => 1, sym, Symbol("a"), Symbol.for("a"), 0n, 1n, 2n ** 70n, 2n ** 70n + 1n, 10n ** 30n / 10n ** 30n, new String("a")];
const truth = values.map(v => !!v), same = values.map(a => values.map(b => a === b));
const text = (typeof same[0][0] === "boolean") && same.map(r => r.map(Number).join("")).join();

function truthy(v) { return v ? 1 : 2; }
function not(v) { return !v; }
function eq(a, b) { return a === b ? "y" : "n"; }
function ne(a, b) { return a !== b; }
function isName(a) { return a === "ab" ? 1 : a === "\u4e00" ? 2 : a === "" ? 3 : a === null ? 4 : 0; }
function busy(a, b, c, d, e, f, g, h) {
    const p = a === b, q = c === d, r = e !== f, s = g === h, t = a ? 1 : 0, u = h ? 2 : 0, v = d === a, w = b !== g, x = c ? 4 : 0;
    return [p, q, r, s, t, u, v, w, x, a === h, b ? 1 : 0].join() + (e ? "e" : "-") + (f ? "f" : "-") + (g ? "g" : "-");
}
function busyWant(a, b, c, d, e, f, g, h) {
    const is = (x, y) => same[x][y], t = x => truth[x];
    return [is(a, b), is(c, d), !is(e, f), is(g, h), t(a) ? 1 : 0, t(h) ? 2 : 0, is(d, a), !is(b, g), t(c) ? 4 : 0, is(a, h), t(b) ? 1 : 0].join() + (t(e) ? "e" : "-") + (t(f) ? "f" : "-") + (t(g) ? "g" : "-");
}
class Node { constructor(a, b) { this.a = a; this.b = b; this.c = null; this.d = undefined; this.e = 0; this.f = ""; } }
function fill(o, v, w) { o.a = v; o.b = w; o.c = v; o.d = o; o.e = null; o.f = w; return o; }
function move(o, p, q) { const x = o.a, y = p.b, z = q.c; o.a = y; p.b = z; q.c = x; o.d = p; p.d = q; q.d = undefined; o.f = "s"; p.f = 1; q.f = 1.5; return x === q.c && y === o.a; }

const kept = []; for (let i = 0; i < 20; i++) kept.push(new Node(i, i));
let seed = 7; const rnd = k => (seed = (seed * 1103515245 + 12345) & 0x7fffffff) % k, N = values.length;
for (let round = 0; round < 60; round++) {
    for (let i = 0; i < N; i++) {
        check(truthy(values[i]), truth[i] ? 1 : 2, "truthy"); check(not(values[i]), !truth[i], "not");
        const j = rnd(N), v = values[i], w = values[j];
        check(eq(v, w), same[i][j] ? "y" : "n", "eq " + i + " " + j); check(ne(v, w), !same[i][j], "ne " + i + " " + j); check(eq(v, v), same[i][i] ? "y" : "n", "eq itself " + i);
        check(isName(v), v === "ab" ? 1 : v === "\u4e00" ? 2 : v === "" ? 3 : v === null ? 4 : 0, "names");
        const k = [i, j, rnd(N), rnd(N), rnd(N), rnd(N), rnd(N), rnd(N)];
        check(busy(...k.map(x => values[x])), busyWant(...k), "busy " + k);
        const o = kept[rnd(20)], p = new Node(v, w), at = rnd(20);
        fill(o, v, w); check(eq(o.a, v) + eq(o.b, w) + eq(o.c, v), same[i][i] ? "y" + (same[j][j] ? "y" : "n") + "y" : "n" + (same[j][j] ? "y" : "n") + "n", "fill"); check(o.d, o, "fill, itself"); check(o.e, null, "fill, null");
        fill(p, { at }, [w]); fill(kept[at], p, p.a); check(kept[at].a.a.at, at, "new values in old objects"); check(p.b[0] === w || w !== w, true, "an array in a new object");
        const q = kept[rnd(20)], r = kept[rnd(20)];
        if (q !== r) { q.a = { x: round }; r.b = "r" + round; const m = move(q, r, p); check(m, true, "move"); check(q.a, "r" + round, "moved"); check(p.c.x, round, "moved on"); }
    }
    if (round % 20 === 0 && globalThis.gc) gc();
}
// elements, appends, characters and calls of the engine
function put(a, i, v) { a[i] = v; return a[i]; }
function append(a, v) { a[a.length] = v; return a.length; }
function pushes(a, v, w) { a.push(v); a.push(w); return a.length; }
function swap(a, i, j) { const x = a[i], y = a[j]; a[i] = y; a[j] = x; a[0] = null; return a[i]; }
function code(s, i) { return s.charCodeAt(i); }
function codes(s, t, i, j) { return s.charCodeAt(i) * 65536 + t.charCodeAt(j); }
function build(a, b, c) { return [a, { p: b, [String(c)]: c }, `${typeof a}-${typeof b}`, (x => x === a)]; }
function threw(f, x) { try { f(x); return "no"; } catch (e) { return e.constructor.name + (e.message.length > 0); } }
const texts = ["plain text", "wide \u4e00\u0416", "a longer text of which a part is taken".slice(9, 30), "wide \u4e00\u0416 and longer than that".slice(4, 25), "x"];
const was = texts.map(t => Array.from(t, c => c.codePointAt(0)));
for (let round = 0; round < 400; round++) {
    const a = [1, "b", null, { round }], old = kept[round % 20], i = round % 4, v = values[round % N], w = values[(round * 5 + 3) % N];
    old.list = old.list || [old]; const l = old.list;
    check(Object.is(put(a, i, v), v), true, "put"); check(Object.is(put(a, i, w), w), true, "put again"); check(put(a, i, a), a, "put itself");
    const o = { round }; check(append(l, o), l.length, "append"); check(l[l.length - 1], o, "appended"); check(put(l, 0, o), o, "a new one in an old array"); check(put(l, 0, "s" + round), "s" + round, "a new string");
    check(pushes(l, v, w), l.length, "push"); check(Object.is(l[l.length - 2], v) && Object.is(l[l.length - 1], w), true, "pushed"); if (l.length > 40) l.length = 1;
    const h = [1, , 3]; check(Object.is(put(h, 1, v), v), true, "over a hole"); check(append(h, 7), 4, "append after it"); check(h[3], 7, "and there it is");
    const t = round % texts.length, u = (round * 3 + 1) % texts.length, p = round % texts[t].length, q = round % texts[u].length;
    const k = l.length - 1, first = l[0], end = l[k]; swap(l, k, 0); check(l[0], null, "swap"); if (k > 0) check(l[k], first, "swapped");
    check(code(texts[t], p), was[t][p], "code"); check(codes(texts[t], texts[u], p, q), was[t][p] * 65536 + was[u][q], "codes");
    const b = build(v, w, round); check(Object.is(b[0], v) && Object.is(b[1].p, w) && b[1][round] === round && b[3](v) === (v === v), true, "build"); check(b[2], typeof v + "-" + typeof w, "build, text");
    check(threw(x => { null.y = x; }, v), "TypeErrortrue", "throw"); check(threw(x => JSON.parse("{" + x), round), "SyntaxErrortrue", "throw from the engine");
}
// one function made several times
const make = () => { class P { constructor(v) { this.v = v; this.w = null; } set(v, w) { if (v === this.v) return w ? 1 : 0; this.v = v; this.w = w; return this.w === w ? 2 : 3; } } return P; };
for (let k = 0; k < 6; k++) {
    const P = make(), p = new P(k);
    for (let i = 0; i < 3000; i++) { const v = values[i % N], w = values[(i * 7 + k) % N], b = p.v === v, r = p.set(v, w); check(r, b ? w ? 1 : 0 : w === w ? 2 : 3, "copy " + k); }
}
if (bad) throw new Error(bad + " of " + n + " differ");
print("ok", n, text.length);
