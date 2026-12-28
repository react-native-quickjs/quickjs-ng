// Something that lives goes while garbage that a search has found still waits to be freed, a piece at a time:
//   maps   weak maps, whose values are dead with their keys: each map gives up a value that is garbage already
//   regs   the targets of registries that are garbage: no job may get the value that such a registry holds
// gc-run tests/gc/goes-while-garbage-waits.js maps|regs restore|free|end, with QJS_GC_PIECES=100 QJS_GC_LOCAL=1 QJS_GC_FLOOR=1 QJS_GC_GROW=5, and with
// QJS_GC_PIECES=20 QJS_GC_THREAD=1 QJS_GC_READ_MB=0. Needs a build with QJS_GC_TRACE; one with assertions or a sanitizer finds more.
const { reader } = dom, [what, when] = scriptArgs.slice(1);
const thread = reader(6, null, 0) >= 0, PROVEN = 13, CARRY = 14, IDLE = 0, RESTORE = 5, FREE = 6, SHAPES = 7;
const spin = n => { let s = 0; for (let i = 0; i < n; i++) s = (s + i) | 0; return s; };
let grow = [], keep = [], grown = 0, live = [], hits = 0, called = 0, bad = 0, fresh = false;
const more = () => { const a = []; for (let i = 0; i < 300; i++) a.push({ i }); grow[++grown % 500] = a; };
const makes = {
    maps(i) {
        // half of the values are older than their keys, half of them have a finalizer, and half are held by their keys as well
        const m = new WeakMap(), old = i & 2 ? (i & 1 ? { k: null, list: [i] } : new Map()) : null, k = { i };
        const v = old || (i & 1 ? { k, list: [k] } : new Map([[k, k]]));
        if (old) { if (i & 1) v.k = k; else v.set(k, k); }
        k.self = k; if (i & 4) k.v = v;
        m.set(k, v); live.push(m);
    },
    regs(i) {
        const t = { i }, held = i & 1 ? { tag: 'held', i } : [1, 2, 3], cb = h => { called++; if (h !== held) bad++; };
        const r = new FinalizationRegistry(cb);
        held.r = r; held.self = held; held.cb = cb; cb.r = r;
        r.register(t, held); live.push(t);
    }
};
function phase() {
    const s = thread ? reader(6, null, 0) : 0, p = reader(7, null, 0);
    return !thread ? p : s === PROVEN ? RESTORE : s === CARRY ? Math.max(RESTORE, p) : s === 0 ? IDLE : 1;
}
const AT = { restore: RESTORE, free: FREE, end: SHAPES }[when];
(async () => {
    for (let round = 0; round < 12 && hits < 2; round++) {
        for (let i = 0; i < 5000; i++) makes[what](i);
        fresh = false;                          // it has to be a search that began after the garbage was made
        for (let k = 0; k < 10000 && live.length; k++) {
            const p = phase();
            if (p === IDLE) fresh = true;
            if (fresh && p >= AT) { hits++; live = []; for (let j = 0; j < 40; j++) more(); }
            more(); spin(100);
            keep.push(new Array(60).fill(k));           // the heap has to grow for the next search
        }
        live = []; grow = []; keep = [];
        await null;
    }
    for (let i = 0; i < 50; i++) await null;
    print(bad ? `FAIL: ${bad} jobs got something else` : hits ? `ok, in time ${hits} times, jobs ${called}` : 'FAIL: never in time');
})().catch(e => print('FAIL', e));
