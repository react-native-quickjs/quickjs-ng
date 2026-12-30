// An object that is put into the next new object at once no longer waits for the reconcile. A register names it still when that other object dies.
const N = 2000, keep = new Array(N).fill(null);
function step(i) {
    const inner = { i, s: "s" + (i & 7) }, f = { v: i }, outer = { inner, f, again: inner };
    keep[i % N] = outer;                    // most live long: they are made old where they are made
    if (i % 5 === 0) keep[i % N] = null;    // the outer one dies while `inner` is in use
    let sum = 0;
    for (let k = 0; k < 20; k++) { const x = { k, y: { k } }; sum += x.y.k; }
    if (sum !== 190 || inner.i !== i || inner.s !== "s" + (i & 7) || f.v !== i) throw Error("lost at " + i);
    return inner;
}
let last = null, bad = 0;
for (let i = 0; i < 200000; i++) {
    const o = step(i);
    if (last !== null && last.i !== i - 1) bad++;
    last = o;
    const p = keep[(i * 7) % N];
    if (p !== null && (p.inner !== p.again || p.inner.i !== p.f.v)) bad++;
}
if (bad) throw Error(bad + " wrong");
print("ok");
