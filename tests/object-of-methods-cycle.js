// An object whose methods captured the variable it is in is freed when nothing else holds it, and stays whole when something does.
import { assert } from "./assert.js";

const dead = (n) => { const o = { v: n, a() { return o.b() + 1; }, b() { return o.v; }, get c() { return o.a(); } }; return o.a() + o.c; };
const self = (n) => { const f = (k) => k ? f(k - 1) + 1 : n; return f(3); };
const returned = (n) => { const o = { v: n, a() { return o.b() + 1; }, b() { return o.v++; } }; return o; };
const method = (n) => { const o = { v: n, a() { return o.b() + 1; }, b() { return o.v; } }; return o.a; };
const bound = (n) => { const o = { v: n, a() { return this === o ? o.b() : -1; }, b() { return o.v; } }; return o.a.bind(o); };
const other = (n) => { const o = { v: n, a() { return o.b(); }, b() { return o.v; } }; const get = () => o; return get; };
const inner = (n) => { const o = { v: n, a() { return () => o.b(); }, b() { return o.v; } }; return o.a(); };
const kept = [];
const stored = (n) => { const o = { v: n, a() { return o.b(); }, b() { return o.v; } }; kept.push(o.b); return o.a(); };
const shared = (n, list) => { const o = { v: n, a() { return o.b(); }, b() { return o.v; } }; list.o = o; return o.a(); };
const swapped = (n) => { let o = { v: n, a() { return o.v; } }; const first = o; o = { v: n + 1, a() { return o.v; } }; return first; };
const withSuper = (n) => { const o = { __proto__: { z() { return n; } }, z() { return super.z() + o.k; }, k: 1 }; return [o.z(), n & 1 ? o.z.bind(o) : null]; };
const two = (n) => { const o = { a() { return p.b(); }, b() { return n; } }, p = { a() { return o.b(); }, b() { return o.b() + 1; } }; return n & 1 ? o : o.a(); };
const many = (n) => { const o = { last() { return o.v; } }; for (let i = 0; i < 80; i++) o["m" + i] = () => o.v + i; o.v = n; return o.m79() + o.last(); };
function* steps(n) { const o = { v: n, a() { return o.v++; } }; yield o.a(); yield o.a(); return o; }
const weak = (n) => { const o = { v: n, a() { return o.v; } }; return [new WeakRef(o), o.a()]; };
const thrown = (n) => { const o = { v: n, a() { throw o; } }; o.a(); };
const recursive = (n) => { const o = { a() { return n ? recursive(n - 1) + o.b() : 0; }, b() { return 1; } }; return o.a(); };

const live = [];
for (let i = 0; i < 1500; i++) {
    assert(dead(i), 2 * i + 2);
    assert(self(i), i + 3);
    const r = returned(i);
    assert(method(i)(), i + 1);
    assert(bound(i)(), i);
    assert(other(i)().a(), i);
    assert(inner(i)(), i);
    assert(stored(i), i);
    const list = {};
    assert(shared(i, list), i);
    assert(swapped(i).a(), i + 1);
    const s = withSuper(i);
    assert(s[0], i + 1);
    if (s[1]) assert(s[1](), i + 1);
    const t = two(i);
    assert(i & 1 ? t.a() : t, i + 1);
    if (i % 10 === 0) assert(many(i), 2 * i + 79);
    const g = steps(i);
    assert(g.next().value, i); assert(g.next().value, i + 1); assert(g.next().value.a(), i + 2);
    const w = weak(i), alive = w[0].deref();
    assert(w[1], i); if (alive) assert(alive.a(), i);
    try { thrown(i); } catch (e) { assert(e.v, i); }
    if (i % 100 === 0) assert(recursive(20), 20);
    live.push(r, list, t);
    if (live.length > 300) live.splice(0, 150);
    assert(r.a(), i + 1); assert(r.v, i + 1); assert(list.o.a(), i);
}
kept.forEach((b, i) => assert(b(), i));
live.forEach((x) => { if (x && x.o) assert(x.o.a(), x.o.v); });
