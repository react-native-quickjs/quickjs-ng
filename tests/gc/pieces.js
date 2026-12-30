// Random changes to a graph of many kinds of objects while collections in pieces are open. Every node knows what it holds in a second way, as
// numbers, and is compared with that. Arguments: SEED STEPS. Run it with QJS_GC_PIECES=20 and QJS_GC_PIECES_CHECK=1.
const [seed0, steps] = (globalThis.scriptArgs ?? process.argv.slice(1)).slice(1).map(Number);
let seed = seed0 || 1;
const rnd = n => { seed = (Math.imul(seed, 1103515245) + 12345) >>> 0; return (seed >>> 8) % n; };
const N = 400;
let next = 1, made = 0;

function* gen(o) { let k = o; for (;;) { const cell = k; const f = () => cell; k = yield f; } }
class Base { #hidden; constructor(o) { this.#hidden = o; } get held() { return this.#hidden; } set held(o) { this.#hidden = o; } }
class Derived extends Base { }

// a holder of one reference: how to make it, read it and change it
const kinds = [
    () => { const o = { a: null }; return { obj: o, get: () => o.a, set: v => { o.a = v; } }; },
    () => { const o = []; return { obj: o, get: () => o[0], set: v => { o.length ? o[0] = v : o.push(v); } }; },
    () => { let c = null; const f = () => c; return { obj: f, get: f, set: v => { c = v; } }; },
    () => { const m = new Map(); return { obj: m, get: () => m.get(1), set: v => { m.set(1, v); } }; },
    () => { const s = new Set(); return { obj: s, get: () => { for (const v of s) return v; }, set: v => { s.clear(); s.add(v); } }; },
    () => { const o = new Derived(null); return { obj: o, get: () => o.held, set: v => { o.held = v; } }; },
    () => { let g = gen(null), f = g.next().value; return { obj: g, get: () => f(), set: v => { f = g.next(v).value; } }; },
    () => { const key = {}, w = new WeakMap(); return { obj: [key, w], get: () => w.get(key), set: v => { w.set(key, v); } }; },
    () => { const o = { q: [] }; return { obj: o, get: () => o.q[0], set: v => { o.q.unshift(v); if (o.q.length > 1) o.q.pop(); } }; },
    () => { const o = {}; return { obj: o, get: () => o.x, set: v => { delete o.x; o['p' + rnd(50)] = 1; o.x = v; } }; },
    () => { let b = null; const t = {}; return { obj: t, get: () => b?.(), set: v => { b = (function () { 'use strict'; return this; }).bind(v); } }; },
    () => { const p = new Proxy({ v: null }, {}); return { obj: p, get: () => p.v, set: v => { p.v = v; } }; },
    // the reference is somewhere in an array that is looked at in portions, and changes its place without being counted
    () => {
        if (rnd(12)) { const o = [null]; return { obj: o, get: () => o[0], set: v => { o[0] = v; } }; }
        const o = new Array(9000 + rnd(9000)).fill(null);
        let at = rnd(o.length);
        return {
            obj: o,
            get: () => {
                switch (rnd(8)) {
                case 0: o.reverse(); at = o.length - 1 - at; break;
                case 1: { const n = rnd(3000); if (n <= at) { o.splice(0, n); at -= n; while (n && o.length < 9000) o.push(null); } break; }
                case 2: { const v = o.pop(); o.unshift(v); at = (at + 1) % o.length; break; }
                case 3: if (at > 0) { o.push(o.shift()); at--; } break;
                case 4: { const v = o[at]; o[at] = null; at = rnd(o.length); o[at] = v; break; }
                }
                return o[at];
            },
            set: v => { o[at] = v; },
        };
    },
];

function node() {
    const id = next++, h = kinds[rnd(kinds.length)]();
    made++;
    return { id, h, pad: rnd(3) ? null : new Array(rnd(20)).fill({ id }), child: 0, self: null };
}
const table = Array.from({ length: N }, node);
const weak = [];

function link(a, b) {
    a.h.set(b); a.child = b === null ? 0 : b.id;
    if (rnd(4) === 0) a.self = a;               // a cycle that only the collector can free
}
function check(a) {
    let n = 0;
    while (a && n++ < 30) {
        const c = a.h.get();
        if ((c ? c.id : 0) !== a.child) throw Error(`node ${a.id} holds ${c && c.id} and not ${a.child}`);
        if (a.pad) for (const p of a.pad) if (p.id !== a.id) throw Error(`node ${a.id}: its array holds ${p.id}`);
        a = c;
    }
}
async function later(a) { const id = a.id; await null; const b = a.h.get(); await null; if (a.id !== id || b !== a.h.get() && a.child === (b ? b.id : 0)) throw Error('after await'); }

// Functions that wait for promises only a gate can settle: nothing but the promise holds them until then.
const gates = [];
let opened = 0, woken = 0;
async function wait(p, a) {
    const id = a.id, mine = { id, a };
    const v = await p;
    if (mine.id !== id || mine.a !== a || a.id !== id || v !== -id) throw Error('the waiting function lost what it held');
    woken++;
}
function gate(a) {
    const g = { id: a.id, open: null };
    const p = new Promise(r => { g.open = r; });
    wait(p, a);
    p.then(v => { if (v !== -g.id) throw Error('the wrong value'); });
    gates.push(g);
}
function openGate(i) { const [g] = gates.splice(i, 1); g.open(-g.id); opened++; }

function step() {
    const i = rnd(N), j = rnd(N);
    switch (rnd(14)) {
    case 0: case 1: case 2: { const old = table[i]; table[i] = node(); if (rnd(2)) { link(table[i], old); link(old, null); } else link(old, old); break; }
    case 3: case 4: case 5: link(table[i], table[j]); break;
    case 6: { const c = table[i].h.get(); if (c) { table[j] = c; link(table[i], null); } break; }      // the only reference moves
    case 7: weak.push({ ref: new WeakRef(table[i]), id: table[i].id }); if (weak.length > 200) weak.shift(); break;
    case 8: { const w = weak[rnd(weak.length || 1)], o = w?.ref.deref(); if (o) { if (o.id !== w.id) throw Error('deref'); check(o); table[j] = o; } break; }
    case 9: later(table[i]); break;
    case 10: { const t = table.splice(i, 5); t.sort((a, b) => (check(a), a.id - b.id)); table.push(...t); break; }
    case 11: { const q = [table[i], table[j]]; table[j] = q.pop(); table[i] = q.shift(); break; }
    case 12: gate(table[i]); if (gates.length > 3000) openGate(0); break;
    case 13: if (gates.length) openGate(rnd(gates.length)); break;
    }
    check(table[i % table.length]);
}
let done = 0;
function round() {
    for (let k = 0; k < 2000 && done < steps; k++, done++) step();
    for (const a of table) check(a);
    if (done < steps) Promise.resolve().then(() => Promise.resolve()).then(round); else finish();
}
function finish() {
    while (gates.length) openGate(0);
    Promise.resolve().then(() => Promise.resolve()).then(() => {
        if (woken !== opened) throw Error(`${opened} gates were opened and ${woken} functions went on`);
        print(`ok ${made} nodes`);
    });
}
globalThis.print ??= console.log;
round();
