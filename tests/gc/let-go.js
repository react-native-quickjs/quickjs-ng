// Old objects lose their last reference while a search has their counts, and then a full collection begins.
let seed = 7; const rnd = n => { seed = (Math.imul(seed, 1103515245) + 12345) & 0x7fffffff; return (seed >>> 8) % n; };
const N = 60000, live = [];
const make = i => ({ i, b: { i, c: [i, { i }] }, f: () => i });
for (let i = 0; i < N; i++) live.push(make(i));
let bad = 0;
for (let r = 0; r < 60; r++) {
    for (let k = 0; k < 6; k++) {
        for (let j = 0; j < 1500; j++) { const i = rnd(N); if (j & 1) live[i] = make(i); else live[i].b = { i, c: [i, { i }] }; }
        const g = []; for (let j = 0; j < 3000; j++) { const o = { j, me: null }; o.me = o; g.push(o); }
    }
    if (r & 1) std.gc();
}
for (let i = 0; i < N; i++) { const o = live[i]; if (o.i !== i || o.b.i !== i || o.b.c[1].i !== i || o.f() !== i) bad++; }
if (bad) throw Error("wrong " + bad);
print("ok");
