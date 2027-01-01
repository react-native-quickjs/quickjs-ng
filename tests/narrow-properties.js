/* Properties that fit in 4 bytes until one does not, in code that has been compiled for those that fit */
import { assert } from "./assert.js";

const odd = [0.5, -0, NaN, 2 ** 30, 2 ** 30 - 1, -(2 ** 30), -(2 ** 30) - 1, 2 ** 31, -(2 ** 31), 2 ** 53, "text", "long ".repeat(300), 10n, -(2n ** 70n),
             null, undefined, true, false, Symbol("s"), [1], { a: 1 }, () => 1];

/* A run of stores in a constructor, each with a value that the code does not know */
class Six {
    constructor(a, b, c, d, e, f) { this.a = a; this.b = b; this.c = c; this.d = d; this.e = e; this.f = f; }
}
function make(a, b, c, d, e, f) { return new Six(a, b, c, d, e, f); }
function check(o, v) {
    assert(Object.is(o.a, v[0]) && Object.is(o.b, v[1]) && Object.is(o.c, v[2]) && Object.is(o.d, v[3]) && Object.is(o.e, v[4]) && Object.is(o.f, v[5]), true);
}
{
    const kept = [];
    for (let i = 0; i < 3000; i++) {
        const v = [i, "s" + i, null, kept[i >> 1], i & 1 ? true : undefined, -i];
        const o = make(...v);
        check(o, v);
        kept.push(o);
    }
    for (let i = 0; i < odd.length * 6; i++) {
        const v = [1, 2, 3, 4, 5, 6];
        v[i % 6] = odd[i / 6 | 0];
        check(make(...v), v);
    }
    for (let i = 1; i < 3000; i++)
        check(kept[i], [i, "s" + i, null, kept[i >> 1], i & 1 ? true : undefined, -i]);
}

/* An integer that leaves the 31 bits and comes back */
{
    const step = (o, by) => { o.n = o.n + by; o.m += by; return o; };
    for (const start of [2 ** 30 - 1500, -(2 ** 30) + 1500, 2 ** 31 - 1500, -(2 ** 31) + 1500]) {
        const o = { n: start, m: start, s: "x" };
        const by = Math.sign(start);
        for (let i = 1; i <= 3000; i++)
            assert(step(o, by).n === start + i * by && o.m === o.n, true);
        for (let i = 2999; i >= 0; i--)
            assert(step(o, -by).n === start + i * by && o.m === o.n, true);
        assert(o.s, "x");
    }
}

/* A variable that walks a list, and is the value of something else on one way only */
{
    const list = n => { let l = null; for (let i = 0; i < n; i++) l = { next: l, id: i, mark: i % 5 ? null : "m" + i }; return l; };
    const id = x => x;
    function walk(l, want) {
        let last = null, seen = 0, text = "", p = l;
        while (p !== null) {
            if (p.id === want)
                last = id(p);
            if (p.mark)
                text += p.mark;
            seen++;
            const q = p.next;
            p = q;
        }
        return [last, seen, text, p];
    }
    const l = list(20);
    for (let i = 0; i < 2000; i++) {
        const [last, seen, text, end] = walk(l, i % 23);
        assert(i % 23 < 20 ? last.id : last, i % 23 < 20 ? i % 23 : null);
        assert(seen, 20);
        assert(text, "m15m10m5m0");
        assert(end, null);
    }
    l.next.next.next.next = undefined;
    let threw = false;
    try { walk(l, 1); } catch (e) { threw = e instanceof TypeError; }
    assert(threw, true);
}

/* Properties handed to what is not compiled in place: comparisons of texts, truth, concatenation, calls, stores */
{
    const a = [], texts = ["ab", "a" + "b".repeat(1), "", "0", "ab".repeat(40)];
    for (let i = 0; i < 40; i++)
        a.push({ t: texts[i % 5], u: i % 3 ? texts[i % 4] : i, w: null });
    const f = (x, y) => { x.w = y.t; return (x.t === y.t ? 1 : 0) + (x.u ? 2 : 0) + (x.t == y.u ? 4 : 0) + `${x.w}|`.length * 8; };
    const g = (x, y) => (x.t === y.t ? 1 : 0) + (Boolean(x.u) ? 2 : 0) + (x.t == y.u ? 4 : 0) + (String(y.t).length + 1) * 8;
    for (let r = 0; r < 20; r++)
        for (const x of a)
            for (const y of a)
                assert(f(x, y), g(x, y));
}

/* An object made to inherit from leaves the others of its class as they are */
{
    function Base(k) { this.k = k; this.next = null; }
    Base.prototype.get = function () { return this.k; };
    function Derived(k) { Base.call(this, k); this.more = k + 1; }
    Derived.prototype = new Base(0);
    Derived.prototype.constructor = Derived;
    let sum = 0;
    for (let i = 0; i < 3000; i++) {
        const b = new Base(i), d = new Derived(i);
        b.next = d;
        sum += b.get() + b.next.get() + d.more;
    }
    assert(sum, 3 * (2999 * 3000 / 2) + 3000);
}

/* Objects that only go into the next one, many at once, and outlive it */
{
    let tree = null, n = 0;
    const build = d => d === 0 ? { v: [d, n++], s: "leaf" + n } : { l: build(d - 1), r: build(d - 1) };
    const count = t => t.l ? count(t.l) + count(t.r) : t.v.length === 2 && t.s.startsWith("leaf") ? 1 : NaN;
    for (let i = 0; i < 30; i++) {
        const old = tree;
        tree = { old: i % 4 ? old : null, l: build(8), r: build(3) };
        assert(count(tree), 264);
    }
}
