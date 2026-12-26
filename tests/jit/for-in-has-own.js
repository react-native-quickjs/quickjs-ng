// hasOwnProperty in a for-in loop: of the object the loop is over, of others, of names from elsewhere, and with a function that is another one.
function fail(what) { throw new Error(what); }
const own = Object.prototype.hasOwnProperty;
function count(o) { let n = 0; for (const k in o) if (own.call(o, k)) n++; return n; }
function count2(o) { let n = 0; for (const k in o) if (o.hasOwnProperty(k)) n++; return n; }
function common(o, q) { let n = 0; for (const k in o) if (own.call(q, k)) n++; return n; }
function named(o, name) { let n = 0; for (const k in o) if (own.call(o, name)) n++; return n; }
function by(o, f) { let n = 0; for (const k in o) if (f.call(o, k)) n++; return n; }
function gone(o) { let n = 0; for (const k in o) { delete o.b; if (own.call(o, k)) n++; } return n; }
const proto = { p: 1, q: 2 };
function child() { const o = Object.create(proto); o.a = 1; o.p = 3; return o; }
for (let i = 0; i < 4000; i++) {
    const a = { a: i, b: 2, c: 3 }, b = { c: 1, a: 2 }, c = child();
    if (count(a) !== 3 || count2(a) !== 3) fail("all");
    if (count(c) !== 2 || count2(c) !== 2) fail("not those above: " + count(c));
    if (common(a, b) !== 2 || common(b, a) !== 2 || common(a, a) !== 3) fail("of another object");
    if (named(a, "a") !== 3 || named(a, "z") !== 0 || named(a, "b") !== 3) fail("another name");
    if (by(a, own) !== 3) fail("the function");
    if (i % 100 === 99 && (by(a, function (k) { return k === "a"; }) !== 1 || by(a, Object.prototype.propertyIsEnumerable) !== 3 || by(c, Object.prototype.isPrototypeOf) !== 0))
        fail("another function");
    if (gone({ a: 1, b: 2, c: 3 }) !== 2) fail("a deleted one");
    if (count([1, 2, 3]) !== 3 || count("abc") !== 3) fail("elements");
}
print("ok");
