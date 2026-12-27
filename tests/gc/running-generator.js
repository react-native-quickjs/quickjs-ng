// What a generator or an async function holds in its arguments is in use also while it runs, and while a collection in pieces that began when it
// was suspended goes on. Run it with QJS_GC_PIECES=20 QJS_GC_PIECES_CHECK=1, and without.
function spin(n) { let t = 0, o = null; for (let i = 0; i < n; i++) { o = { i, o: i & 15 ? o : null }; t += o.i & 1; } return t; }
function* gen(o, id) { for (;;) { spin(3000); if (o.id !== id || o.list[0].id !== id) throw Error("what a generator holds is gone"); yield id; } }
async function wait(o, id, turns) { while (turns--) { await null; spin(3000); if (o.id !== id || o.list[0].id !== id) throw Error("what an async function holds is gone"); } return id; }
const make = id => ({ id, list: [{ id }] });
const gens = [], ballast = [];
for (let i = 0; i < 30000; i++) ballast.push({ i, me: null }), ballast[i].me = ballast[i];
for (let i = 0; i < 200; i++) { const g = gen(make(i), i); g.next(); g.self = g; gens.push(g); }
for (let k = 0; k < 8; k++) for (let i = 0; i < 200; i++) if (gens[i].next().value !== i) throw Error("value");
(async () => {
    const all = [];
    for (let i = 0; i < 200; i++) all.push(wait(make(i), i, 6));
    (await Promise.all(all)).forEach((v, i) => { if (v !== i) throw Error("async value"); });
    print("ok");
})().catch(e => { print(e); throw e; });
