// The frame of a generator or an async function knows its captured variables without counting them. Closures over them die in cycles, with the
// variable, while the frame lives, makes another closure over the same variable and ends. Run it with QJS_GC_PIECES=300 QJS_GC_LOCAL=0, and without.
function* gen(id) {
    let x = { id };
    (function () { const f = () => x; f.me = f; })();
    yield 0;
    const again = () => x;
    yield again;
    x = { id: id + 1 };
}
async function later(id, gate) {
    let x = { id };
    (function () { const f = () => x; f.me = f; })();
    await gate;
    return () => x;
}
function grow(n) { const a = []; for (let i = 0; i < n; i++) { const o = { i, me: null, b: { i } }; o.me = o; a.push(o); } return a; }
const N = 20000;
let bad = 0, kept = [];
for (let round = 0; round < 6; round++) {
    const gens = [], held = [];
    for (let i = 0; i < N; i++) { const g = gen(i); g.next(); gens.push(g); }
    let j = 0;
    for (let k = 0; k < 40; k++) {
        kept = grow(8000);                      // garbage in cycles that is large enough for a search, a part of it at each turn
        for (let i = 0; i < 500; i++, j++) {
            held.push(gens[j].next().value);
            if (j & 1) gens[j].next();          // the frame ends, the old variable may still wait to be freed
            grow(4);
        }
    }
    for (let i = 0; i < N; i++) if (held[i]().id !== i + (i & 1)) bad++;
}
// Each turn of the job queue makes a few closures, in the middle of a search.
const opens = [], waits = [];
for (let i = 0; i < N; i++) waits.push(later(i, new Promise(r => opens.push(r))));
(async () => {
    for (let k = 0; k < N; k += 50) {
        if (k % 1000 === 0) kept = grow(20000);
        for (let i = k; i < k + 50; i++) opens[i]();
        await null;
        grow(200);
    }
    const generators = bad;
    (await Promise.all(waits)).forEach((f, i) => { if (f().id !== i) bad++; });
    if (bad) throw Error("wrong " + generators + " of generators, " + (bad - generators) + " of async functions");
    print("ok");
})().catch(e => { print(e); throw e; });
