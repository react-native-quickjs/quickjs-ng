// The reader of another thread is stopped in the middle of an object, and what the object holds changes without a count. Each case needs the call that tells the
// reader (gcp_reorder, gcp_changes, gcp_gone): with it switched off (QJS_GC_NOHOOK, the bit is beside the case) the reader counts a reference twice, and
// something that lives is taken for dead. For that the object must live only by a holder that is no member (`far`), in a cycle with what is changed, no register
// may name it while it is armed, and the code that changes it must have run before: only then does it take the ways that count nothing.
// gc-run tests/gc/hooks.js CASE 0, with QJS_GC_PIECES=300 QJS_GC_THREAD=1 QJS_GC_SMALL=1 QJS_GC_READ_ALL=1 QJS_GC_READ_CHECK=1
const { reader } = dom, name = scriptArgs[1], ARMED = 7, CARRY = 14;
const spin = n => { let s = 0; for (let i = 0; i < n; i++) s = (s + i) | 0; return s; };
const grow = [];
const more = () => { const a = []; for (let i = 0; i < 200; i++) a.push({ i }); if (grow.length < 400) grow.push(a); };
const SIZE = +scriptArgs[3] || 19, other = new Map();
function wait(f) { for (let k = 0; k < 6000; k++) { if (f()) return true; more(); spin(20000); } return false; }
const stands = () => reader(1, null, 0) === 1;
function leave() { const n = reader(4, null, 0); reader(2, null, 0); return wait(() => reader(4, null, 0) > n); }
const fill = n => { const a = []; for (let i = 0; i < n; i++) a[a.length] = i; return a; };
const pair = (h, m, n) => { const x = { id: n, list: m }; h.x = x; return x; };

const cases = {
    // bit 0: the elements go down by one place, and where the last one was it can still be read
    reorder: {
        make(h) { const m = fill(9); m[8] = pair(h, m, 1); },
        at: h => reader(0, h.x.list, 1),
        change(h) { h.x.list.shift(); },
        good: h => h.x.id === 1 && h.x.list[7] === h.x,
    },
    // bit 0 as well, but the call is one that only compiled code makes: with the JIT on, and after the function has run often enough to be compiled
    splice: {
        warm: 30000,
        make(h) { const m = fill(9); m[8] = pair(h, m, 1); },
        at: h => reader(0, h.x.list, 1),
        change(h) { h.x.list.splice(0, 1); },
        good: h => h.x.id === 1 && h.x.list[7] === h.x,
    },
    // bit 1: the elements move to a larger block, and the holder, an array that is full, grows into the old one
    storage: {
        far: () => [],
        make(h) {
            const m = fill(SIZE + 1), x = { id: 1, list: m };
            m[0] = x; h.length = 0;
            for (let i = 0; i < SIZE; i++) h[h.length] = i === 5 ? x : i;
        },
        at: h => reader(0, h[5].list, 1),
        change(h) {
            for (let i = 0; i < 40; i++) h[5].list[h[5].list.length] = i;
            h[h.length] = 7;
        },
        good: h => h[5].id === 1 && h[5].list[0] === h[5] && h.length === SIZE + 1,
    },
    // bit 3: a record goes, and its block becomes a record of another map: from there on the reader reads that one
    record: {
        make(h, o) { const m = new Map(); m.set(1, pair(h, m, 1)); for (let i = 2; i <= 9; i++) m.set(i, i); o.clear(); o.set(1, h.x); o.set(2, 2); },
        at: h => reader(0, h.x.list, 1),
        change(h, o) { h.x.list.delete(2); o.set(3, 3); },
        good: h => h.x.id === 1 && h.x.list.size > 1,
    },
};
if (name === 'weak') {
    // bit 4: the dead are taken out a piece at a time, and a weak reference still finds them
    const refs = [];
    const make = () => { for (let i = 0; i < 200000; i++) { const o = { i, self: null }; o.self = o; refs.push(new WeakRef(o)); } };
    make();
    os.setTimeout(() => {
        let seen = 0, tried = 0;
        wait(() => {
            const s = reader(6, null, 0);
            if (s < ARMED || s > CARRY) return false;
            for (let j = 0; j < 500; j++) { const i = (tried * 611) % refs.length; tried++; const o = refs[i].deref(); if (o !== undefined) { seen++; if (o.i !== i || o.self !== o) throw Error('wrong'); } }
            return tried > 100000;
        });
        print('weak ok tried ' + tried + ' found ' + seen);
        if (tried === 0) throw Error('none');
    }, 1);
} else {
    const c = cases[name], holder = c.far || (() => ({ x: null })), far = holder(), h2 = holder(), o2 = new Map();
    for (let i = 0; i < (c.warm || 60); i++) { c.make(h2, o2); c.change(h2, o2); if (!c.good(h2)) throw Error('the case is wrong'); }
    c.make(far, other); std.gc();
    reader(5, far, 0); reader(5, other, 0);
    c.at(far);
    if (!wait(stands)) throw Error('no stop');
    c.change(far, other);
    leave();
    print(name + (c.good(far) ? ' ok' : ' wrong') + ' commits ' + reader(3, null, 0));
}
