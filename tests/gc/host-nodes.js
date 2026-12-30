// Objects of the host, which hold others where only their class can tell, are in cycles with each other and with objects of every other kind. What is garbage is
// finalized once, whatever else dies with it, and what lives keeps all that it holds: also a node that a finalizer lets go of and that something else holds.
// gc-run tests/gc/host-nodes.js SEED ROUNDS
const { create, add, set, at, nodes } = dom, N = 3000;
let seed = +scriptArgs[1] || 1, rounds = +scriptArgs[2] || 300, made = 0, noted = 0, taken = 0;
const rnd = n => { seed = (Math.imul(seed, 1103515245) + 12345) & 0x7fffffff; return (seed >>> 8) % n; };
const registry = new FinalizationRegistry(() => noted++);
const before = nodes(), live = new Array(N).fill(null), refs = [], shared = [];
for (let i = 0; i < 50; i++) { const s = create(); s.id = -1 - i; add(s, { text: "s" + i }); shared.push(s); }

// a small tree with a name that is a string of its own; each child leads back, in one of many ways
function tree(i) {
    const root = create(), id = made++;
    root.id = id; root.i = i; root.name = "node " + id;
    add(root, shared[rnd(50)]);                         // more than this holds it
    add(root, "text " + id);
    add(root, { root, id });
    for (let k = 0; k < 5; k++) {
        const c = create();
        c.id = id; c.up = root;
        add(root, c);
        switch (rnd(9)) {
        case 0: add(c, () => root.id + c.id); break;
        case 1: add(c, new Map([[c, root], ["k", { c }]])); break;
        case 2: add(c, [root, c, [c, "x" + id]]); break;
        case 3: c.ref = new WeakRef(root); add(c, c); break;
        case 4: registry.register(c, 0); add(c, root); break;
        case 5: add(c, new Proxy({ root }, {})); break;
        case 6: add(c, new Set([root]).values()); break;
        case 7: Object.defineProperty(c, "get", { get() { return root; } }); add(c, new Uint8Array(8)); break;
        case 8: add(c, function* () { yield root; }()); at(c, 0).next(); break;
        }
    }
    if (rnd(20) === 0) refs.push(new WeakRef(root));
    return root;
}
function whole(root, i) {
    const id = root.id;
    if (root.i !== i || root.name !== "node " + id || !(at(root, 0).id < 0) || at(at(root, 0), 0).text !== "s" + (-1 - at(root, 0).id)) return false;
    if (at(root, 1) !== "text " + id || at(root, 2).root !== root || at(root, 2).id !== id) return false;
    for (let k = 3; k < 8; k++) if (at(root, k).id !== id || at(root, k).up !== root) return false;
    return true;
}
function round() {
    for (let k = 0; k < 400; k++) {
        const i = rnd(N);
        if (rnd(4)) live[i] = tree(i);
        else if (live[i]) { const c = create(); c.id = live[i].id; c.up = live[i]; add(c, live[i]); set(live[i], 3 + rnd(5), c); }
        else live[i] = null;
    }
    for (let k = 0; k < 5 && refs.length; k++) {        // one that is dead may still be found, and lives then
        const o = refs.splice(rnd(refs.length), 1)[0].deref();
        if (o) { taken++; if (!whole(o, o.i)) throw Error("a node that was found is not whole"); }
    }
    for (const j = rnd(N), r = live[j]; r; ) { if (!whole(r, j)) throw Error("a live node has changed"); break; }
    if (--rounds) return os.setTimeout(round, 0);
    for (let i = 0; i < N; i++) if (live[i] && !whole(live[i], i)) throw Error("a live node has changed at the end");
    refs.length = 0;
    os.setTimeout(end, 0);
}
function end() {
    const alive = live.filter(x => x).length;
    std.gc();
    std.gc();       // a word left on the native stack may be the address of a young object, which is old after the first one and goes with this
    if (nodes() - before !== alive * 6 + 50) throw Error(`${nodes() - before} nodes are left, and ${alive * 6 + 50} are in use`);
    live.fill(null);
    std.gc();
    if (nodes() - before !== 50) throw Error(`${nodes() - before - 50} nodes are never finalized`);
    print("ok", made, "trees", taken, "found");
}
round();
