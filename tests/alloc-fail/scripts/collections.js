out = (function () {
    const m = new Map(), s = new Set(), w = new WeakMap(), ws = new WeakSet(), ks = [];
    for (let i = 0; i < 70; i++) { const k = { i }; ks.push(k); m.set(i % 2 ? k : "k" + i, i); s.add(i / 2); w.set(k, { k }); ws.add(k); }
    for (let i = 0; i < 70; i += 3) { m.delete("k" + i); s.delete(i); w.delete(ks[i]); }
    const g = Map.groupBy([1, 2, 3, 4], (x) => x % 2 ? "o" : "e"), r = new WeakRef(ks[1]), f = new FinalizationRegistry(() => {});
    f.register(ks[2], 1, ks[2]); f.unregister(ks[2]);
    let n = 0; for (const [k, v] of m) n += v; s.forEach((x) => { n += x; });
    return [m.size, s.size, n, w.has(ks[1]), ws.has(ks[5]), g.get("o").join(), r.deref().i, s.union(new Set([1000])).size, [...m.keys()].length].join();
})();
