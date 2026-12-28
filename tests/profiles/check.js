import * as std from "qjs:std";
const [, what, file] = scriptArgs;
const text = std.loadFile(file);
const data = JSON.parse(text);
function assert(ok, why) { if (!ok) throw Error(why); }

if (what === "cpu") {
    const nodes = new Map(data.nodes.map(n => [n.id, n]));
    assert(nodes.size === data.nodes.length, "ids are unique");
    assert(data.nodes[0].callFrame.functionName === "(root)", "the root is first");
    assert(data.samples.length === data.timeDeltas.length && data.samples.length > 50, "samples: " + data.samples.length);
    const total = data.timeDeltas.reduce((a, b) => a + b, 0);
    assert(data.timeDeltas.every(d => d >= 0) && total <= data.endTime - data.startTime, "times grow");
    const parent = new Map();
    for (const n of data.nodes)
        for (const c of n.children ?? []) {
            assert(nodes.has(c) && !parent.has(c), "a tree");
            parent.set(c, n.id);
        }
    // the time of a sample is that until the next one
    const time = new Map();
    let deepest = 0;
    data.samples.forEach((id, i) => {
        const names = new Set();
        let depth = 0;
        for (let n = id; n !== undefined; n = parent.get(n)) {
            const name = nodes.get(n).callFrame.functionName;
            names.add(name);
            depth += name === "deep";
        }
        deepest = Math.max(deepest, depth);
        for (const n of names)
            time.set(n, (time.get(n) ?? 0) + (data.timeDeltas[i + 1] ?? 0) / 1000);
    });
    const of = n => time.get(n) ?? 0;
    assert(of("long") > 2.5 * of("short") && of("long") > 100, `long ${of("long")} short ${of("short")}`);
    assert(of("spin") >= of("long") + of("short"), "spin is in both");
    assert(of("native") > 0 && of("sort") > 0, "native functions: " + [...time.keys()]);
    assert(deepest === 41, "recursion: " + deepest);
    const long = data.nodes.find(n => n.callFrame.functionName === "long").callFrame;
    assert(long.url.endsWith("busy.js") && long.lineNumber === 8 && +long.scriptId > 0, "place: " + JSON.stringify(long));
    const lines = data.nodes.filter(n => n.callFrame.functionName === "spin").flatMap(n => n.positionTicks ?? []).map(t => t.line);
    assert(lines.length > 0 && lines.every(l => l >= 1 && l <= 6), "lines: " + lines);
    // a loop without calls: nothing in it tells where the frame is but the loop itself
    for (const [name, from, to] of [["callFree", 30, 31], ["whileLoop", 38, 39], ["doLoop", 45, 47], ["endless", 53, 56]]) {
        const ticks = data.nodes.filter(n => n.callFrame.functionName === name).flatMap(n => n.positionTicks ?? []);
        const count = of => of.reduce((sum, t) => sum + t.ticks, 0);
        assert(count(ticks) > 5 && count(ticks.filter(t => t.line >= from && t.line <= to)) >= count(ticks) * 0.9,
            name + ", a loop without calls: " + JSON.stringify(ticks));
    }
} else if (what === "alloc") {
    const sizes = new Map(), ids = new Set();
    (function walk(n) {
        ids.add(n.id);
        sizes.set(n.callFrame.functionName, (sizes.get(n.callFrame.functionName) ?? 0) + n.selfSize);
        n.children.forEach(walk);
    })(data.head);
    assert(data.samples.length > 10 && data.samples.every(s => ids.has(s.nodeId) && s.size > 0), "samples: " + data.samples.length);
    assert(sizes.get("allocates") > 1e6, "allocates: " + sizes.get("allocates"));
    assert((sizes.get("short") ?? 0) < 1e5, "short allocates nothing");
} else {
    const { meta, node_count, edge_count } = data.snapshot;
    const NF = meta.node_fields.length, EF = meta.edge_fields.length;
    assert(data.nodes.length === node_count * NF && data.edges.length === edge_count * EF, "counts");
    const type = i => meta.node_types[0][data.nodes[i * NF]], name = i => data.strings[data.nodes[i * NF + 1]];
    const size = i => data.nodes[i * NF + 3];
    const first = [0], ids = new Set();
    for (let i = 0; i < node_count; i++) {
        first.push(first[i] + data.nodes[i * NF + 4]);
        ids.add(data.nodes[i * NF + 2]);
    }
    assert(first[node_count] === edge_count, "the nodes' edges are all edges");
    assert(ids.size === node_count, "ids are unique");
    const edges = i => {
        const out = [];
        for (let e = first[i]; e < first[i + 1]; e++) {
            const t = meta.edge_types[0][data.edges[e * EF]], n = data.edges[e * EF + 1], to = data.edges[e * EF + 2];
            assert(to % NF === 0 && to / NF < node_count, "an edge ends at a node");
            out.push({ type: t, name: t === "element" || t === "hidden" ? n : data.strings[n], to: to / NF });
        }
        return out;
    };
    const go = (from, ...path) => path.reduce((at, p) => {
        const e = edges(at).find(e => e.name === p);
        assert(e, `${name(at)} has ${p}`);
        return e.to;
    }, from);
    // everything can be reached, over edges that hold
    const seen = new Set([0]);
    for (const at of seen)
        for (const e of edges(at))
            if (e.type !== "weak")
                seen.add(e.to);
    assert(seen.size === node_count, `reached ${seen.size} of ${node_count}`);
    const global = edges(0).find(e => e.type === "shortcut").to;
    const parcels = [];
    for (let i = 0; i < node_count; i++)
        if (type(i) === "object" && name(i) === "Parcel" && edges(i).some(e => e.name === "label"))
            parcels.push(i);
    assert(parcels.length === 5, "parcels: " + parcels.length);
    const root = go(global, "root");
    assert(parcels.includes(root) && parcels.includes(go(root, "next")) && parcels.includes(go(global, "list", 0)), "names of edges");
    assert(name(go(root, "label")) === "label of a parcel" && type(go(root, "label")) === "string", "strings");
    assert(edges(go(global, "table")).some(e => parcels.includes(e.to)), "what a Map holds");
    assert(edges(go(global, "weak")).some(e => e.type === "weak" && e.name === "target" && e.to === root), "a weak edge");
    const closure = go(global, "closure");
    assert(type(closure) === "closure" && name(closure) === "holder", "closure: " + name(closure));
    assert(edges(closure).some(e => e.type === "context" && e.name === "captured"), "a captured variable");
    assert(parcels.includes(go(closure, "captured", "value")), "and its value");
    assert(size(go(global, "numbers", "buffer")) >= 100000 || edges(go(global, "numbers")).some(e => size(e.to) >= 100000), "bytes of a buffer");
    const LF = meta.location_fields.length;
    let found = false;
    for (let i = 0; i < data.locations.length; i += LF)
        found ||= data.locations[i] / NF === closure && data.locations[i + 2] === 9;
    assert(found, "where the closure is written");
}
