// Programs that work in frames of 16.7 ms beside a heap of a given size, to see how long memory work stops them. They run in gc-run and in node:
//   programs.js PROGRAM MB [FRAMES] [fast|paced|FRAME:TIME] [bare]      fast: no waiting for the next frame; paced: 60 in a second; 8:3: one every
//   8 ms, and at most 3 ms of what is left of it for the collector; bare: without what is in use at the end, which takes two collections
// Marks in the record of stops: 1 the heap is built, 2 a frame works, 3 it waits for the next one, 4 the end.
"use strict";
(function () {
const node = typeof std === "undefined";
const args = node ? process.argv.slice(2) : scriptArgs.slice(1);
const [name, mbs, nf, mode] = args, MB = +mbs, FRAMES = +(nf || 300), fast = mode === "fast";
const [EVERY, TIME] = /^[0-9.]+:/.test(mode) ? mode.split(":").map(Number) : [16.667, 1e9];
const now = node ? () => performance.now() : () => os.now() / 1000;
const mark = !node && std.gcMark || function () {};
const later = node ? setTimeout : os.setTimeout;
// nodes that keep what they hold in the engine, where a collector can read it without asking the host
const inEngine = {
    create() { return { v: [] }; }, add(n, x) { n.v.push(x); }, set(n, i, x) { n.v[i] = x; }, at(n, i) { return n.v[i]; }, held: null, hold(x) { this.held = x; }
};
const D = node ? {
    __proto__: inEngine,
    peakKB() { return process.resourceUsage().maxRSS; }, heap() { return process.memoryUsage().heapUsed; }
} : dom;
if (node && process.env.NODE_DOM) Object.assign(D, require(process.env.NODE_DOM));        // node-dom.cc

let seed = 1234567;
function rnd(n) { seed = (Math.imul(seed, 1103515245) + 12345) & 0x7fffffff; return (seed >>> 8) % n; }
// how many things of `bytes` make the heap that was asked for
const count = bytes => Math.max(1, Math.floor(MB * 1048576 / bytes));
let sink = 0;

const programs = {
    // 1. A long list whose rows are replaced.
    list() {
        const n = count(250), rows = new Array(n);
        const row = i => ({ id: i, name: "row " + i, tags: [i, i + 1], pos: { x: i, y: i * 2 } });
        for (let i = 0; i < n; i++) rows[i] = row(i);
        return f => { for (let k = 0; k < 4000; k++) { const i = rnd(n); rows[i] = row(i); } };
    },
    // 2. A tree of components with closures, properties and hooks; one in twenty is made anew in each frame.
    ui() {
        const n = count(1100), comps = new Array(n);
        function render(c, tick) {
            const state = { value: tick, next: null }, set = v => { state.value = v; c.dirty = true; };
            const effect = { create: () => { sink += state.value; }, deps: [tick, set], next: null };
            effect.next = effect;
            c.hooks = { state, set, next: { effect, next: { memo: c.id * 2, deps: [c.id], next: null } } };
            c.el = { type: "div", props: { id: c.id, onClick: () => set(tick + 1), style: { top: tick, left: c.id }, children: [{ type: "span", props: { text: "item " + (tick & 7) } }] } };
            return c;
        }
        for (let i = 0; i < n; i++) {
            const c = { id: i, dirty: false, parent: i ? comps[(i - 1) >> 3] : null, child: [], hooks: null, el: null };
            if (c.parent) c.parent.child.push(c);
            comps[i] = render(c, 0);
        }
        const per = Math.min(2500, Math.ceil(n / 20));
        return f => { for (let k = 0; k < per; k++) render(comps[rnd(n)], f); };
    },
    // 3. A large page is built over many frames, used and left at once; then comes the next.
    pages() {
        const n = count(480), per = 4000, use = 20;
        let page = null, at = 0, left = 0;
        function add(page, i) {
            const parent = i ? page.nodes[rnd(i)] : null;
            const nd = { tag: "div", parent, prev: null, next: null, first: null, attrs: { id: i, cls: "c" + (i & 63) }, on: null };
            if (parent) { nd.next = parent.first; if (parent.first) parent.first.prev = nd; parent.first = nd; }
            if ((i & 3) === 0) nd.on = { click: e => { nd.attrs.id = e; page.hits++; }, node: nd };
            page.nodes.push(nd);
        }
        const fresh = () => ({ nodes: [], hits: 0 });
        page = fresh();
        for (; at < n; at++) add(page, at);
        const step = f => {
            if (at < n) { const e = Math.min(n, at + per); for (; at < e; at++) add(page, at); }
            else if (left++ < use) { for (let k = 0; k < 2000; k++) { const nd = page.nodes[rnd(n)]; if (nd.on) nd.on.click(k); } }
            else { page = fresh(); at = 0; left = 0; }
        };
        step.frames = Math.ceil((Math.ceil(n / per) + use + 1) * 2.2);
        return step;
    },
    // 4. Nodes of the host: native code holds nodes, nodes hold listeners, listeners hold nodes.
    dom(D_ = D) {
        const D = D_;
        const n = count(600), rows = count(600 * 8), root = D.create();
        function row(i) {
            const r = D.create();
            for (let k = 0; k < 7; k++) {
                const c = D.create();
                c.parent = r; c.index = k;
                D.add(r, c);
                D.add(c, e => { sink += e; c.last = r; });
            }
            r.data = { id: i };
            return r;
        }
        for (let i = 0; i < rows; i++) D.add(root, row(i));
        D.hold(root);
        return f => { for (let k = 0; k < 300; k++) { const i = rnd(rows); D.at(D.at(D.at(root, i), rnd(7)), 0)(1); D.set(root, i, row(i)); } };
    },
    // The same with nodes that keep their children and listeners in an array of the engine.
    domvals() { return programs.dom(inEngine); },
    // Short-lived cycles all the time beside a heap that stays: every one outlives the nursery, waits in a ring for a while and is dropped.
    churn() {
        const n = count(110), keep = new Array(n), ring = new Array(20000);
        for (let i = 0; i < n; i++) keep[i] = { id: i, a: { v: i }, b: [i, i + 1] };
        let at = 0;
        return f => {
            for (let k = 0; k < 6000; k++) {
                const a = { id: k, peer: null, load: [k, f, k + f], run: null }, b = { id: -k, peer: a, load: null, run: null };
                a.peer = b;
                b.run = () => a.id + f;
                ring[at] = a;
                at = (at + 1) % ring.length;
            }
            sink += keep[rnd(n)].a.v;
        };
    },
    // 5. A feed that only grows, and a cache that throws out what was not used for longest.
    feed() {
        const n = count(420), cache = new Map(), log = [];
        const item = i => ({ key: "k" + i, at: i, body: { text: "message number " + i, likes: 0 }, prev: null });
        for (let i = 0; i < n; i++) { cache.set("k" + i, item(i)); if ((i & 3) === 0) log.push({ i, t: "line " + i }); }
        let next = n;
        return f => {
            for (let k = 0; k < 2000; k++) {
                const hit = cache.get("k" + (next - 1 - rnd(n)));
                if (hit) { cache.delete(hit.key); cache.set(hit.key, hit); hit.body.likes++; }
                const it = item(next);
                cache.set(it.key, it);
                const old = cache.keys().next().value;
                cache.delete(old);
                if ((next++ & 3) === 0) log.push({ i: next, t: "line " + next });
            }
        };
    },
    // 6. An editor: a persistent tree with undo. Nearly all of it lives long.
    editor() {
        const n = count(150), W = 16, undo = [];
        const leaf = i => ({ text: "line " + i, marks: null, len: 6 });
        let level = [];
        for (let i = 0; i < n; i++) level.push(leaf(i));
        let depth = 0;
        while (level.length > 1) {
            const up = [];
            for (let i = 0; i < level.length; i += W) up.push({ kids: level.slice(i, i + W), len: 0 });
            level = up;
            depth++;
        }
        let root = level[0];
        function edit(nd, d, i, v) {
            if (d === 0) return v;
            const kids = nd.kids.slice(), k = Math.floor(i / W ** (d - 1)) % W;
            if (kids[k] === undefined) return nd;
            kids[k] = edit(kids[k], d - 1, i, v);
            return { kids, len: nd.len + 1 };
        }
        return f => {
            for (let k = 0; k < 200; k++) {
                const i = rnd(n);
                undo.push(root);
                if (undo.length > 2000) undo.splice(0, 1000);
                root = edit(root, depth, i, leaf(i));
            }
        };
    },
    // 7. A game: many small objects that die at once, beside a world that stays.
    game() {
        const n = count(330), world = [];
        for (let i = 0; i < n; i++) world.push({ id: i, pos: { x: rnd(1000), y: rnd(1000) }, vel: { x: rnd(3) - 1, y: rnd(3) - 1 }, near: null });
        const live = Math.min(n, 4000);
        const add = (a, b) => ({ x: a.x + b.x, y: a.y + b.y }), scale = (a, s) => ({ x: a.x * s, y: a.y * s });
        return f => {
            const base = rnd(n - live + 1);
            for (let i = 0; i < live; i++) {
                const e = world[base + i], o = world[base + (i * 7 + f) % live];
                const p = add(e.pos, scale(e.vel, 0.016)), d = add(p, scale(o.pos, -1));
                if (d.x * d.x + d.y * d.y < 100) e.near = o;
                e.pos = p;
            }
        };
    },
    // 8. Promises, async functions and generators that wait in great numbers.
    tasks() {
        const n = count(900), wait = new Array(n);
        async function task(i) { let sum = i; for (;;) { const v = await new Promise(r => { wait[i] = r; }); if (v < 0) return sum; sum += v; } }
        function* gen(i) { for (;;) i += yield { value: i }; }
        const gens = new Array(n >> 2);
        for (let i = 0; i < n; i++) task(i);
        for (let i = 0; i < gens.length; i++) (gens[i] = gen(i)).next();
        return f => {
            for (let k = 0; k < 1000; k++) {
                const i = rnd(n);
                if ((k & 3) === 0) { wait[i](-1); task(i); } else wait[i](1);
                const g = rnd(gens.length);
                gens[g].next(1);
                if ((k & 7) === 0) (gens[g] = gen(g)).next();
            }
        };
    },
    // 9. Weak maps, weak references and registries in quantity, and buffers.
    weak() {
        const n = count(750), keys = new Array(n), wm = new WeakMap(), refs = new Array(n), reg = new FinalizationRegistry(h => { sink += h; });
        const bufs = [];
        const put = i => { const o = { i, self: null }; o.self = o; keys[i] = o; wm.set(o, { owner: o, data: [i] }); refs[i] = new WeakRef(o); if ((i & 3) === 0) reg.register(o, i); };
        for (let i = 0; i < n; i++) put(i);
        return f => {
            for (let k = 0; k < 800; k++) { const i = rnd(n); if (refs[i].deref()) sink++; put(i); }
            bufs[f % 8] = new Float64Array(128 * 1024 + f);
        };
    },
    // 10. The worst ones. Each builds something beside the heap for some frames and drops it at once.
    droplist() { return drop(5e6, () => { let h = null; return { add(i) { h = { v: i, next: h }; }, end() { h = null; } }; }); },
    dropcycle() { return drop(1e6, () => { let h = null, first = null; return { add(i) { h = { v: i, next: h }; if (!first) first = h; }, close() { first.next = h; }, end() { h = first = null; } }; }); },
    hub() { return drop(1e6, () => { let hub = { all: [] }; return { add(i) { hub.all.push({ i, hub }); }, end() { hub = null; } }; }); },
    wide() { return drop(1e6, () => { let o = {}; return { add(i) { o["p" + i] = { i }; }, end() { o = null; } }; }); }
};

function drop(n, make) {
    const keep = programs.list(), total = n, per = Math.ceil(n / 60);
    let t = null, at = 0;
    const step = f => {
        keep(f);
        if (t === null) { t = make(); at = 0; }
        for (const e = Math.min(total, at + per); at < e; at++) t.add(at);
        if (at === total) { if (t.close) t.close(); t.end(); t = null; }
    };
    step.frames = 150;
    return step;
}

const work = [];
let late = 0;
let gcs = [];
if (node) new (require("perf_hooks").PerformanceObserver)(l => { for (const e of l.getEntries()) gcs.push([e.startTime, e.duration, e.detail.kind]); }).observe({ entryTypes: ["gc"] });

mark(1);
const t0 = now(), step = programs[name](), built = now() - t0;
const frames = nf && nf !== "0" ? FRAMES : step.frames || 300;
let f = 0, due = 0, first = 0;
function frame() {
    if (f === 0) { mark(0); first = now(); }
    const a = now();
    if (due !== 0 && !fast) late = Math.max(late, a - due);     // what was done between the frames took too long, or a timer was late
    mark(2);
    step(f);
    // the jobs of the frame run before the next timer: the end of the frame is behind them
    Promise.resolve().then(() => Promise.resolve()).then(() => {
        const b = now();
        mark(3);
        work.push(b - a);
        if (++f >= frames) return finish();
        due = Math.max(b, a + EVERY);
        if (!fast && D.idle) D.idle(Math.min(due - b - 1, TIME));     // the rest of the frame, but for a margin
        later(frame, fast ? 0 : Math.max(0, Math.floor(due - now())));
    });
}
function finish() {
    mark(4);
    later(() => {
        const s = work.slice().sort((x, y) => x - y), q = p => s[Math.min(s.length - 1, Math.floor(s.length * p))].toFixed(2);
        const g = gcs.filter(e => e[0] >= first).map(e => e[1]).sort((x, y) => y - x);
        console.log(JSON.stringify({ program: name, mb: MB, frames, built: Math.round(built), median: +q(0.5), p99: +q(0.99), max: +q(1), missed: work.filter(t => t > EVERY).length, late: fast ? undefined : +late.toFixed(2),
                                     peakMB: Math.round(D.peakKB() / 1024), heapMB: Math.round(D.heap() / 1048576), gcs: g.length, gcmax: g.length ? +g[0].toFixed(2) : undefined,
                                     gctotal: g.length ? +g.reduce((x, y) => x + y).toFixed(1) : undefined }));
        if (D.split && args[4] !== "bare") {
            globalThis.held = step;     // the program is alive while its heap is counted
            const v = D.split(), m = x => +(x / 1048576).toFixed(1);
            console.log(JSON.stringify({ split: name, inuse: m(v[0]), live: m(v[1]), dead: m(v[0] - v[1]), free: m(v[2] - v[0]), objects: m(v[3]), outside: m(v[4]), shapes: m(v[5]), strings: m(v[6]), code: m(v[7]), blocks: v[8] }));
        }
    }, 100);
}
later(frame, 50);
})();
