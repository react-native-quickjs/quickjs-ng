// A full collection begins while old objects that lost their last reference are held until the next reconcile, and nothing else waits.
// QJS_GC_PIECES=300 QJS_GC_THREAD=1 QJS_GC_READ_MB=0 QJS_GC_READ_ALL=1 QJS_GC_READ_STALL=30 QJS_GC_LOCAL=0
const N = 100000, live = [];
const make = i => ({ i, b: { i, c: [i, i + 1] } });
for (let i = 0; i < N; i++) live.push(make(i));
std.gc();
let bad = 0, at = 0, sum = 0;
for (let r = 0; r < 60; r++) {
    for (let k = 0; k < 3000; k++) live.push(make(live.length));     // the heap grows: a walk
    for (let k = 0; k < 400; k++) {                                   // time for its steps, and no garbage
        for (let x = 0; x < 3000; x++) sum = (sum + x) | 0;
        if (k % 100 === 99) { at = (at + 7919) % N; live[at] = make(at); live[at + 1] = make(at + 1); }
    }
    std.gc();
}
for (let i = 0; i < live.length; i++) if (live[i].i !== i || live[i].b.i !== i || live[i].b.c[1] !== i + 1) bad++;
if (bad) throw Error("wrong " + bad);
print("ok");
