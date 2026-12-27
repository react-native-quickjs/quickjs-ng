// Keys that only the shape of garbage counts and that a local variable names: symbols, and strings that are the engine's own atoms.
// Run it with QJS_GC_PIECES=300 QJS_GC_THREAD=10 QJS_GC_LOCAL=0.
function grow(n) { const a = []; for (let i = 0; i < n; i++) { const o = { i, me: null, b: { i } }; o.me = o; a.push(o); } return a; }
let bad = 0, kept = null, id = 0;
function make(k) { const o = { [k]: 1, me: null }; o.me = o; return o; }         // a cycle; its shape has the key
function first(o) { return Object.keys(o)[0]; }
function age(a, b, c, d) { const old = [make(a), make(b), make(c), make(d)]; kept = grow(20000); return old.length; }
function string(s) { const o = make(s); kept = grow(5000); return first(o); }
function round() {
    const n = id; id += 8;
    let a = Symbol("s" + n), b = Symbol("s" + (n + 1)), c = Symbol("s" + (n + 2)), d = Symbol("s" + (n + 3));
    age(a, b, c, d);                            // the objects have grown old and are garbage now
    age(Symbol("z"), Symbol("z"), Symbol("z"), Symbol("z"));    // where that call had its registers there is something else now
    let e = string("k" + n), f = string("k" + (n + 1)), g = string("k" + (n + 2)), h = string("k" + (n + 3));
    string("z" + n);
    for (let k = 0; k < 700; k++) { kept = grow(4000); for (let i = 0; i < 40; i++) make(Symbol("x" + i)), first({ ["y" + n + "_" + k + "_" + i]: 1 }); }
    if (a.description !== "s" + n) bad++;
    if (b.description !== "s" + (n + 1)) bad++;
    if (c.description !== "s" + (n + 2)) bad++;
    if (d.description !== "s" + (n + 3)) bad++;
    if (e !== "k" + n) bad++;
    if (f !== "k" + (n + 1)) bad++;
    if (g !== "k" + (n + 2)) bad++;
    if (h !== "k" + (n + 3)) bad++;
}
for (let r = 0; r < 2; r++) { round(); std.err.puts("round " + r + " is over\n"); }
if (bad) throw Error("wrong " + bad);
print("ok");
