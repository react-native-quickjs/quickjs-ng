// Generators that run a few steps only, many at a time, in each other, left early, thrown into, and with more registers than a mask has bits.
function fail(what) { throw new Error(what); }
function* five(o) { yield o; yield { o }; yield 3; const t = yield 4; return t; }
function* count(n) { for (let i = 0; i < n; i++) yield i; }
function* deep(n) { if (n > 0) { yield n; yield* deep(n - 1); } }
function* names(o) { for (const k in o) { const v = [k, o[k]]; yield v; } }
function* guarded(log) { try { yield 1; yield 2; } catch (e) { yield e; } finally { log.push("end"); } }
function* wide(a) {
    let v0 = a, v1 = a + 1, v2 = a + 2, v3 = a + 3, v4 = a + 4, v5 = a + 5, v6 = a + 6, v7 = a + 7, v8 = a + 8, v9 = a + 9;
    yield v0 + v9;
    const f = [v0, [v1, [v2, [v3, [v4, [v5, [v6, [v7, [v8, [v9, [v0, [v1, [v2, [v3, [v4, [v5, [yield v1, v2 + v3]]]]]]]]]]]]]]]]];
    yield f.flat(20).length;
    yield v0 + v1 + v2 + v3 + v4 + v5 + v6 + v7 + v8 + v9;
}
let open = [];
for (let i = 0; i < 4000; i++) {
    const o = { i }, g = five(o);
    if (g.next().value !== o || g.next().value.o !== o || g.next().value !== 3 || g.next().value !== 4) fail("values");
    const last = g.next(o);
    if (!last.done || last.value !== o || !g.next().done) fail("the end");
    let s = 0;
    for (const x of count(i % 9)) { for (const y of count(3)) s += x * y; }
    if (s !== 3 * (i % 9) * (i % 9 - 1) / 2) fail("loops " + s);
    if ([...deep(4)].join() !== "4,3,2,1") fail("in each other");
    let t = "";
    for (const [k, v] of names({ a: 1, b: "x" + i, c: o })) t += k + (k === "c" ? v.i : v);
    if (t !== "a1bx" + i + "c" + i) fail("names " + t);
    const log = [], h = guarded(log);
    h.next();
    if (i % 3 === 0) { if (h.throw("bad" + i).value !== "bad" + i || !h.next().done) fail("throw"); }
    else if (i % 3 === 1) { if (h.return(7).value !== 7) fail("return"); }
    else for (const x of h) { if (x !== 2) fail("the rest"); }
    if (log.length !== 1) fail("finally " + log.length);
    const w = wide(i);
    if (w.next().value !== 2 * i + 9 || w.next().value !== i + 1 || w.next("in").value !== 18 || w.next().value !== 10 * i + 45 || !w.next().done) fail("wide");
    /* many that stand at a `yield` while others run, and that die there */
    const k = five({ keep: [i, "s" + i] });
    k.next();
    open.push(k);
    if (open.length === 60) {
        for (let j = 0; j < 60; j += 2) if (open[j].next().value.o.keep[1] !== "s" + (i - 59 + j)) fail("a kept one");
        open = open.slice(50);
        open = [];
    }
}
print("ok");
