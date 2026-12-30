// A large structure is dropped and the heap is collected at once, twice: what has no reference left is freed once, also when collections go in
// pieces and the time of a piece is over long before all of it is freed. Run it with QJS_GC_PIECES=20, and without.
import * as std from "qjs:std";
const make = [
    n => { const o = {}; for (let i = 0; i < n; i++) o["p" + i] = { i }; return o; },
    n => { const a = []; for (let i = 0; i < n; i++) a.push(() => i); return a; },
    n => { const m = new Map(); for (let i = 0; i < n; i++) m.set({ i }, [i]); return m; },
    n => { const a = []; for (let i = 0; i < n; i++) a.push({ a, i }); return a; },
];
for (const f of make) {
    const kept = f(1000), many = Array.from({ length: 20000 }, (_, i) => f(i % 4));
    let big = f(100000);
    many.length = 0;
    big = null;
    std.gc();
    std.gc();
    if ((kept.length ?? kept.size ?? Object.keys(kept).length) !== 1000) throw Error("what is in use was changed");
}
print("ok");
