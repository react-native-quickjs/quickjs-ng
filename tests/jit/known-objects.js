// A value that a branch or every way to a place says is an object is not tested again; one that only some ways say it of is.
function assert(a, b, m) { if (!Object.is(a, b)) throw Error(m + ": " + String(a) + ", expected " + String(b)); }
class A { constructor(v, n) { this.v = v; this.n = n; } }
class B { constructor(v) { this.w = v; this.v = v + 1; } }

function byInstance(x) { if (x instanceof A) return x.v; return x === null ? -1 : typeof x === "object" ? x.v : x; }
function notInstance(x) { if (!(x instanceof A)) return x; return x.v; }
function twice(x) { return x instanceof A ? 1 : x instanceof B ? 2 : 0; }
function joined(c, a, b) { let o; if (c) { a.v; o = a; } else { b.v; o = b; } return o.v; }
function halfJoined(c, a, b) { let o = b; if (c) { a.v; o = a; } return c === 2 ? o : o.v; }
function list(l) { let s = 0; while (l instanceof A) { s += l.v; l = l.n; } return l === null ? s : s + l; }
function either(x) { let s = 0; for (let i = 0; i < 3; i++) { if (x instanceof A) { s += x.v; x = x.n; } else if (x instanceof B) { s += x.w; x = 7; } else s += x; } return s; }

const l = new A(1, new A(2, new A(3, null))), m = new A(1, new A(2, 5));
const p = new Proxy(new A(9, null), {});
const bare = Object.create(null); bare.v = 4;

for (let i = 0; i < 30000; i++) {
    assert(byInstance(i & 1 ? l : new B(3)), i & 1 ? 1 : 4, "byInstance");
    assert(notInstance(i & 3 ? l : i), i & 3 ? 1 : i, "notInstance");
    assert(twice(i % 3 === 0 ? l : i % 3 === 1 ? new B(1) : i), i % 3 === 0 ? 1 : i % 3 === 1 ? 2 : 0, "twice");
    assert(joined(i & 1, l, m.n), i & 1 ? 1 : 2, "joined");
    assert(halfJoined(i & 1, l, m.n), i & 1 ? 1 : 2, "halfJoined");
    assert(list(l), 6, "list");
    assert(either(new A(1, new B(2))), 10, "either");
}
for (const x of [null, undefined, 5, -0, 1.5, "s", 10n, true]) {
    assert(byInstance(x), x === null ? -1 : x, "byInstance of " + String(x));
    assert(notInstance(x), x, "notInstance of " + String(x));
    assert(twice(x), 0, "twice of " + String(x));
    assert(halfJoined(2, x === null || x === undefined ? 0 : x, l), x === null || x === undefined ? 0 : x, "halfJoined of " + String(x));
    if (x !== null && x !== undefined) {
        assert(joined(0, l, x), undefined, "joined of " + String(x));
        assert(halfJoined(0, l, x), undefined, "halfJoined after no test of " + String(x));
    }
}
for (const x of [null, undefined]) {
    let e = 0;
    try { joined(0, l, x); } catch (err) { e = err instanceof TypeError; }
    assert(e, true, "joined throws");
    e = 0;
    try { halfJoined(0, l, x); } catch (err) { e = err instanceof TypeError; }
    assert(e, true, "halfJoined throws");
}
assert(byInstance(p), 9, "proxy"); assert(notInstance(p), 9, "proxy, turned round"); assert(byInstance(bare), 4, "no prototype"); assert(notInstance(bare), bare, "no prototype, turned round");
assert(list(m), 8, "list that ends in a number");
