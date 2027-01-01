// One value with so many references that its count comes to the limits of a count of 16 bits, in the nursery and as an old one, and lets go of them all
// again: an object, a string, a variable that closures share, a BigInt and a symbol.
import * as std from "qjs:std";

function check(ok, what) { if (!ok) throw Error(what); }

function run(n) {
    const list = [];
    const o = { a: 1 };
    for (let i = 0; i < n; i++) list.push(o);
    for (let i = 0; i < n; i++) list[i] = i;
    o.b = 2;
    check(o.a + o.b === 3, "object " + n);

    const s = "abc" + n;
    for (let i = 0; i < n; i++) list[i] = s;
    list.length = 0;
    check(s === "abc" + n, "string " + n);

    const f = [];
    {
        const v = { q: n };
        for (let i = 0; i < n; i++) f.push(() => v.q);
    }
    for (let i = 0; i < n; i++) check(f[i]() === n, "closures " + n);
    f.length = 0;

    const b = 123456789012345678901234567890n;
    for (let i = 0; i < n; i++) list.push(b);
    list.length = 0;
    check(b + 1n === 123456789012345678901234567891n, "BigInt " + n);

    const sym = Symbol("x");
    Array(n).fill(sym);
    check(sym.description === "x", "symbol " + n);
}

for (const n of [10, 16380, 16384, 16390, 32766, 32767, 32768, 32770, 50000, 70000, 140000]) {
    run(n);
    run(n);
    std.gc();
}
