out = (function () {
    function* g(n) { try { for (let i = 0; i < n; i++) { const x = yield { i }; if (x) yield* [x, x + 1]; } } finally { yield "end"; } }
    const r = []; const it = g(9); r.push(it.next().value.i, it.next(5).value, it.next().value, it.next().value.i, it.return(3).value, it.next().value);
    for (const x of g(3)) { r.push(typeof x); if (r.length > 8) break; }
    const [p, , q = 4, ...z] = g(5), { a: { b = 2 } = {}, ...y } = { c: 1, d: 2 };
    r.push(p.i, q.i, z.length, b, y.d); r.push(Iterator.from([1, 2, 3, 4]).map((x) => x * 2).filter((x) => x > 2).take(2).toArray().join());
    const o = { *[Symbol.iterator]() { yield 1; yield 2; } }; r.push(...o, Math.max(...o), new Set(o).size, Array.from(o, (x) => x + 1).join());
    return r.join("|");
})();
