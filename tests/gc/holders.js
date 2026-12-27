// Random changes to old objects of every kind that can hold references, by every operation that adds, moves, replaces or removes one, while a collection
// that takes its time is open. Each holder also knows by numbers what it holds and is compared with that, so an object that was freed too early is noticed.
// Arguments: SEED STEPS [KIND,KIND...]. Prints the same with every collector, and in node. Run it as a script (qjs -C --std), for the arguments object of a
// sloppy function.
const [seed0, steps, only] = (globalThis.scriptArgs ?? process.argv.slice(1)).slice(1);
let seed = Number(seed0) || 1;
const rnd = n => { seed = (Math.imul(seed, 1103515245) + 12345) >>> 0; return (seed >>> 8) % n; };
const say = globalThis.print ?? console.log;
let next = 1, moved = 0, late = 0, sum = 0;
const idOf = v => (v === null || v === undefined ? 0 : v.id);
const fail = (kind, what, got, want) => { throw Error(`${kind}: ${what}: ${got}, not ${want}`); };
const node = () => { const n = { id: next++, back: null }; if (rnd(3) === 0) n.pad = [n, { id: n.id }]; return n; };
const same = (kind, got, ids) => {
    if (got.length !== ids.length) fail(kind, 'length', got.length, ids.length);
    for (let i = 0; i < ids.length; i++) if (idOf(got[i]) !== ids[i]) fail(kind, `at ${i}`, idOf(got[i]), ids[i]);
};
// what comes out of a job, later
const arrive = (kind, v, id) => { if (idOf(v) !== id) fail(kind, 'later', idOf(v), id); late++; if (v.k) v.k.look(); };
const NAMES = [...'abcdefghijklmnop'];
const LARGE = 6000;

const kinds = {
    array() {
        let a = [], ids = [];
        const large = rnd(20) === 0;
        if (large) for (let i = 0; i < LARGE; i++) { a.push(null); ids.push(0); }
        return {
            get size() { return large ? 0 : a.length; },
            put(v) {
                const i = rnd(a.length + 1);
                switch (rnd(7)) {
                case 0: a.push(v); ids.push(v.id); break;
                case 1: a.unshift(v); ids.unshift(v.id); break;
                case 2: a.splice(i, 0, v); ids.splice(i, 0, v.id); break;
                case 3: a[a.length] = v; ids.push(v.id); break;
                case 4: a.splice(i, 1, v, v); ids.splice(i, 1, v.id, v.id); break;
                case 5: a.splice(i, 2, v); ids.splice(i, 2, v.id); break;
                default: if (i < a.length) { a[i] = v; ids[i] = v.id; } else { a.push(v, v); ids.push(v.id, v.id); }
                }
            },
            take() {
                if (a.length === 0) return;
                const i = rnd(a.length);
                switch (rnd(6)) {
                case 0: ids.pop(); return a.pop();
                case 1: ids.shift(); return a.shift();
                case 2: ids.splice(i, 1); return a.splice(i, 1)[0];
                case 3: { const v = a[i]; a[i] = a[a.length - 1]; ids[i] = ids[ids.length - 1]; a.length--; ids.length--; return v; }
                case 4: { const v = a[i]; a[i] = null; ids[i] = 0; return v; }
                default: return a[i];
                }
            },
            mix() {
                const n = a.length, i = rnd(n || 1), j = rnd(n || 1);
                switch (rnd(17)) {
                case 0: a.reverse(); ids.reverse(); break;
                case 1: a.sort((x, y) => idOf(x) - idOf(y)); ids.sort((x, y) => x - y); break;
                case 2: if (n) { a.push(a.shift()); ids.push(ids.shift()); } break;
                case 3: if (n) { a.unshift(a.pop()); ids.unshift(ids.pop()); } break;
                case 4: a.copyWithin(i, j, j + 3); ids.copyWithin(i, j, j + 3); break;
                case 5: a = a.slice(); break;
                case 6: a = a.splice(0); break;                         // the values change their owner
                case 7: { const b = [null]; b.push(...a); b.shift(); a = b; break; }
                case 8: a.length = n - (n >> 2); ids.length = n - (n >> 2); break;
                case 9: if (n) { [a[i], a[j]] = [a[j], a[i]]; [ids[i], ids[j]] = [ids[j], ids[i]]; } break;
                case 10: { const v = n ? a[i] : null; for (let k = 0; k < 70; k++) a.push(v); for (let k = 0; k < 70; k++) if (a.pop() !== v) fail('array', 'pop', 0, 1); break; }
                case 11: a = a.toReversed(); ids.reverse(); break;
                case 12: a = a.concat([]); break;
                case 13: if (n) { const v = a[i]; Object.defineProperty(a, i, { get: () => v, configurable: true, enumerable: true }); if (rnd(2)) a = Array.from(a); else Object.defineProperty(a, i, { value: v, writable: true }); } break;
                case 14: if (n) { const v = a[i]; delete a[i]; a[i] = v; } break;
                case 15: a.fill(a[i] ?? null, i, i + 2); ids.fill(ids[i] ?? 0, i, i + 2); break;
                default: a = Array.from(a, x => x);
                }
            },
            look() { same('array', a, ids); },
        };
    },
    object() {
        const o = rnd(2) ? {} : new (class K { })(), ids = NAMES.map(() => -1), put1 = (i, v) => {
            const n = NAMES[i], d = Object.getOwnPropertyDescriptor(o, n), id = idOf(v);
            switch (rnd(5)) {
            case 0: Object.defineProperty(o, n, { get: () => v, set: undefined, configurable: true, enumerable: true }); break;
            case 1: Object.defineProperty(o, n, { value: v, writable: true, configurable: true, enumerable: true }); break;
            case 2: { let held = v; Object.defineProperty(o, n, { get() { return held; }, set(x) { held = x; }, configurable: true, enumerable: true }); break; }
            default: if (d && d.get && !d.set) delete o[n]; o[n] = v;
            }
            ids[i] = id;
        };
        return {
            get size() { return 0; },
            put(v) { put1(rnd(NAMES.length), v); },
            take() {
                const i = rnd(NAMES.length);
                if (ids[i] < 0) return;
                const v = o[NAMES[i]];
                if (rnd(2)) { delete o[NAMES[i]]; ids[i] = -1; } else put1(i, null);
                return v;
            },
            mix() {
                const i = rnd(NAMES.length), j = rnd(NAMES.length);
                switch (rnd(6)) {
                case 0: if (ids[i] >= 0) { const v = o[NAMES[i]]; delete o[NAMES[i]]; put1(i, v); } break;
                case 1: if (ids[i] >= 0 && ids[j] >= 0) { const v = o[NAMES[i]], w = o[NAMES[j]]; put1(i, w); put1(j, v); } break;
                case 2: Object.setPrototypeOf(o, rnd(2) ? { extra: node() } : null); break;
                case 3: for (const n of 'uvwxyzUVWXYZ') o[n] = o; for (const n of 'uvwxyzUVWXYZ') delete o[n]; break;
                // short-lived objects with the same names in other orders: their shapes come and go
                case 4: for (let k = 0; k < 20; k++) { const q = {}; for (let m = 0; m < 5; m++) q[NAMES[rnd(NAMES.length)]] = k; } break;
                default: { const plain = {}; for (const n of Object.keys(o)) if (Object.getOwnPropertyDescriptor(o, n).writable) plain[n] = o[n]; Object.assign(o, plain); }
                }
            },
            look() { for (let i = 0; i < NAMES.length; i++) if (ids[i] < 0 ? NAMES[i] in o : idOf(o[NAMES[i]]) !== ids[i]) fail('object', NAMES[i], idOf(o[NAMES[i]]), ids[i]); },
        };
    },
    private_() {
        class P { #a = null; #b = null; static #last = null; get a() { return this.#a; } set a(v) { P.#last = this.#a; this.#a = v; } swap() { [this.#a, this.#b] = [this.#b, this.#a]; } get b() { return this.#b; } }
        const o = new P();
        let a = 0, b = 0;
        return {
            size: 0,
            put(v) { o.a = v; a = v.id; },
            take() { const v = o.a; o.a = null; a = 0; return v; },
            mix() { o.swap(); [a, b] = [b, a]; },
            look() { same('private', [o.a, o.b], [a, b]); },
        };
    },
    map() {
        let m = new Map(), ids = [], open = null;
        const key = () => (rnd(3) ? next++ : node()), num = k => (typeof k === 'object' ? k.id : k);
        const nth = i => { for (const e of m) if (i-- === 0) return e; };
        const add = (k, v) => { m.set(k, v); ids.push([num(k), idOf(v)]); };
        return {
            get size() { return m.size; },
            put(v) { add(key(), v); },
            take() {
                if (m.size === 0) return;
                const i = rnd(m.size), [k, v] = nth(i);
                m.delete(k); ids.splice(i, 1);
                return v;
            },
            mix() {
                const n = m.size, i = rnd(n || 1);
                switch (rnd(7)) {
                case 0: if (n) { const [k, v] = nth(i); m.delete(k); ids.splice(i, 1); add(k, v); } break;     // the new record can take the place of the old one
                case 1: if (n) { const [k, v] = nth(i); m.delete(k); ids.splice(i, 1); add(key(), v); } break;
                case 2: m = new Map(m); break;
                case 3: { const ks = []; for (let k = 0; k < 60; k++) { ks.push(node()); m.set(ks[k], ks[k]); } for (const k of ks) m.delete(k); break; }
                case 4: open = m.entries(); if (n) { const e = open.next().value; if (num(e[0]) !== ids[0][0]) fail('map', 'iterator', num(e[0]), ids[0][0]); } break;
                case 5: if (n > 2) { let k = 0; for (const [x] of m) if (k++ % 3 === 0) m.delete(x); ids = ids.filter((_, x) => x % 3 !== 0); } break;
                default: if (n) { const [k] = nth(i), v = node(); m.set(k, v); ids[i][1] = v.id; } break;
                }
            },
            look() { let i = 0; if (m.size !== ids.length) fail('map', 'size', m.size, ids.length); for (const [k, v] of m) { if (num(k) !== ids[i][0] || idOf(v) !== ids[i][1]) fail('map', `at ${i}`, `${num(k)} ${idOf(v)}`, ids[i]); i++; } },
        };
    },
    set() {
        let s = new Set(), ids = [];
        const nth = i => { for (const v of s) if (i-- === 0) return v; };
        return {
            get size() { return s.size; },
            put(v) { if (!s.has(v)) { s.add(v); ids.push(v.id); } },
            take() { if (s.size === 0) return; const i = rnd(s.size), v = nth(i); s.delete(v); ids.splice(i, 1); return v; },
            mix() {
                const n = s.size, i = rnd(n || 1);
                switch (rnd(4)) {
                case 0: if (n) { const v = nth(i); s.delete(v); s.add(v); ids.push(ids.splice(i, 1)[0]); } break;
                case 1: s = new Set(s); break;
                case 2: { const all = [...s]; s.clear(); for (const v of all) s.add(v); break; }
                default: s = s.union(new Set([...s]));
                }
            },
            look() { same('set', [...s], ids); },
        };
    },
    weakmap() {
        let w = new WeakMap(), keys = [], ids = [];
        return {
            get size() { return keys.length; },
            put(v) { const k = rnd(4) ? node() : v; if (keys.includes(k)) return; keys.push(k); ids.push(v.id); w.set(k, v); },
            take() { if (!keys.length) return; const i = rnd(keys.length), k = keys.splice(i, 1)[0], v = w.get(k); if (idOf(v) !== ids[i]) fail('weakmap', 'take', idOf(v), ids[i]); ids.splice(i, 1); if (rnd(2)) w.delete(k); return v; },
            mix() { if (rnd(8) === 0) { const old = w; w = new WeakMap(); for (const k of keys) w.set(k, old.get(k)); } else keys.length && w.set(keys[0], w.get(keys[0])); },
            look() { same('weakmap', keys.map(k => w.get(k)), ids); },
        };
    },
    // it holds nothing: what it finds was reached without a counted reference, and is held somewhere else from then on
    weakref() {
        const refs = [], ids = [], found = new Array(20).fill(null);
        let at = 0;
        return {
            get size() { return refs.length; },
            put(v) { refs.push(new WeakRef(v)); ids.push(v.id); if (refs.length > 30) { refs.shift(); ids.shift(); } },
            take() { if (!refs.length) return; const i = rnd(refs.length), v = refs[i].deref(); if (v === undefined) return; if (v.id !== ids[i]) fail('weakref', 'deref', v.id, ids[i]); found[at++ % found.length] = v; },
            mix() { this.take(); },
            look() { for (let i = 0; i < refs.length; i++) { const v = refs[i].deref(); if (v !== undefined && v.id !== ids[i]) fail('weakref', 'look', v.id, ids[i]); } for (const v of found) if (v !== null && v.pad && v.pad[1].id !== v.id) fail('weakref', 'found', v.pad[1].id, v.id); },
        };
    },
    closure() {
        let a = null, b = null, ia = 0, ib = 0;
        const geta = () => a, seta = v => { a = v; }, make = () => { let c = b; return { c: () => c, swap: () => { [a, c] = [c, a]; } }; };
        let inner = make();
        return {
            size: 0,
            put(v) { seta(v); ia = v.id; },
            take() { const v = geta(); seta(null); ia = 0; return v; },
            mix() { if (rnd(3)) { inner.swap(); [ia, ib] = [ib, ia]; } else { b = inner.c(); inner = make(); b = null; } },
            look() { same('closure', [geta(), inner.c()], [ia, ib]); },
        };
    },
    // what waits is held by a generator's variables alone
    generator() {
        const it = (function* () { const q = []; let got = yield; for (;;) { if (got === 1) q.reverse(), got = yield; else if (got) { q.push(got); got = yield; } else got = yield q.length ? q.shift() : undefined; } })(), ids = [];
        it.next();
        return {
            get size() { return ids.length; },
            put(v) { it.next(v); ids.push(v.id); },
            take() { const v = it.next(0).value; if (idOf(v) !== (ids.shift() ?? 0)) fail('generator', 'take', idOf(v), 'that'); return v; },
            mix() { it.next(1); ids.reverse(); },
            look() { for (let n = ids.length; n > 0; n--) this.put(this.take() ?? fail('generator', 'look', 0, 1)); },
        };
    },
    // a generator that waits inside of loops, whose iterators only its frame holds, and that makes closures of its open variables late
    loops() {
        function* walk(a) {
            const mine = arguments;
            for (const v of a) { const f = () => v; yield v; yield f; }
            for (const [k, v] of new Map(a.map(v => [v, v]))) { if (k !== v) fail('loops', 'map', idOf(k), idOf(v)); yield v; }
            const o = {};
            for (const v of a) o['n' + v.id] = v;
            for (const k in o) { yield o[k]; for (const j in o) { if (o[j].id !== Number(j.slice(1))) fail('loops', 'for in', o[j].id, j); if (j === k) break; } }
            for (const v of (function* () { yield* mine[0]; })()) yield v;
        }
        let it = null, wait = [], ids = [], want = [];
        const flow = () => { ids = wait.map(idOf); it = walk(wait); wait = []; const once = [...new Set(ids)]; want = [...ids.flatMap(i => [i, -i]), ...once, ...once, ...ids]; };
        return {
            get size() { return wait.length; },
            put(v) { wait.push(v); },
            take() {
                if (it === null) { if (wait.length === 0) return; flow(); }
                let { value: v, done } = it.next();
                if (done) { if (want.length) fail('loops', 'end', want.length, 0); it = null; return; }
                const id = want.shift();
                if (id < 0) { v = v(); if (idOf(v) !== -id) fail('loops', 'closure', idOf(v), -id); } else if (idOf(v) !== id) fail('loops', 'take', idOf(v), id);
                return v;
            },
            mix() { this.take(); }, look() { },
        };
    },
    waits() {
        const gates = [];
        const hold = async (v, p) => { const id = v.id, mine = [v]; const f = () => mine; const r = await p; if (r !== -id) fail('waits', 'result', r, -id); await null; arrive('waits', v, id); arrive('waits', f()[0], id); return v; };
        return {
            get size() { return gates.length; },
            put(v) { let open; const p = new Promise(r => { open = r; }), id = v.id, q = rnd(2) ? p : new Promise(r => r(p)); hold(v, q).then(w => arrive('waits', w, id)); gates.push([open, id]); },
            take() { if (gates.length) { const [[open, id]] = gates.splice(rnd(gates.length), 1); open(-id); } },
            mix() { if (gates.length > 1) gates.push(gates.shift()); }, look() { },
        };
    },
    promise() {
        const ps = [], ids = [];
        return {
            get size() { return ps.length; },
            put(v) { const p = Promise.resolve(v); ps.push([p, p.then(x => x), new Promise(r => r(p)), Promise.all([v, p]).then(a => a[1])][rnd(4)]); ids.push(v.id); },
            take() { if (!ps.length) return; const i = rnd(ps.length), id = ids.splice(i, 1)[0]; ps.splice(i, 1)[0].then(v => arrive('promise', v, id)); },
            mix() { if (ps.length) { const p = ps[0], id = ids[0]; ps[0] = p.finally(() => { }); p.then(v => arrive('promise', v, id)); } }, look() { },
        };
    },
    asyncgen() {
        const it = (async function* () { let got = yield; for (;;) got = yield await got; })();
        it.next();
        return {
            size: 0,
            put(v) { const id = v.id; it.next(v).then(r => arrive('asyncgen', r.value, id)); it.next({ id }).then(r => arrive('asyncgen', r.value, id)); },
            take() { }, mix() { }, look() { },
        };
    },
    bound() {
        let f = null, ids = [];
        const all = function () { return [this, ...arguments]; };
        return {
            size: 0,
            put(v) { const w = node(); f = all.bind(v, w, v); ids = [v.id, w.id, v.id]; },
            take() { if (f === null) return; const v = f()[0]; f = null; ids = []; return v; },
            mix() { if (f !== null) { const v = node(); f = f.bind(null, v); ids.push(v.id); if (ids.length > 9) this.take(); } },
            look() { same('bound', f === null ? [] : f(), ids); },
        };
    },
    proxy() {
        let t = { v: null }, id = 0;
        const h = { extra: null }, p = new Proxy(t, h);
        return {
            size: 0,
            put(v) { p.v = v; id = v.id; }, take() { const v = p.v; p.v = null; id = 0; return v; },
            mix() { const v = t.v; if (h.get) delete h.get; else h.get = (o, k) => (k === 'v' ? v : o[k]); if (h.get && t.v !== v) fail('proxy', 'mix', 0, 1); if (h.get) { h.set = (o, k, x) => { delete h.get; o[k] = x; return true; }; } },
            look() { same('proxy', [p.v], [id]); },
        };
    },
    // arguments that share their values with the variables of a function whose frame is gone, and ones that wait in a frame
    args() {
        function f(a, b) { const s = arguments; return { s, set(v) { a = v; }, get() { return a; }, swap() { [a, b] = [b, a]; } }; }
        let x = f(null, null), a = 0, b = 0;
        return {
            size: 0,
            put(v) { if (rnd(2)) x.set(v); else x.s[0] = v; a = v.id; },
            take() { const v = x.s[0]; x.set(null); a = 0; return v; },
            mix() { if (rnd(4)) { x.swap(); [a, b] = [b, a]; } else x = f(x.s[0], x.s[1]); },
            look() { same('args', [x.get(), x.s[1]], [a, b]); same('args', [...x.s], [a, b]); },
        };
    },
    iterator() {
        let it = null, ids = [];
        const forms = [a => a.values(), a => new Set(a).values(), a => new Map(a.map((v, i) => [i, v])).values(), a => a.values().map(v => v), a => a.values().filter(() => true), a => Iterator.from({ i: 0, next() { return this.i < a.length ? { value: a[this.i++], done: false } : { value: undefined, done: true }; } }),
            a => a.values().flatMap(v => [v]), a => a.values().drop(0).take(1000)];
        let wait = [];
        return {
            get size() { return wait.length; },
            put(v) { if (!wait.includes(v)) wait.push(v); },
            take() {
                if (it === null) { if (!wait.length) return; ids = wait.map(idOf); it = forms[rnd(forms.length)](wait); wait = []; }
                const { value, done } = it.next();
                if (done) { if (ids.length) fail('iterator', 'end', ids.length, 0); it = null; return; }
                if (idOf(value) !== ids.shift()) fail('iterator', 'take', idOf(value), 'that');
                return value;
            },
            mix() { this.take(); }, look() { },
        };
    },
    proto() {
        let F = null, o = null, id = 0;
        return {
            size: 0,
            put(v) { F = function () { }; if (rnd(2)) F.prototype.v = v; else F.prototype = { v }; o = new F(); id = v.id; },
            take() { if (o === null) return; const v = o.v; delete Object.getPrototypeOf(o).v; o = null; id = 0; return v; },
            mix() { if (o !== null) { o = Object.create(o); if (rnd(6) === 0) this.take(); } },
            look() { if (o !== null) same('proto', [o.v], [id]); },
        };
    },
    global_() {
        const n = `held${next++}`;
        let id = 0;
        globalThis[n] = null;
        return {
            size: 0,
            put(v) { globalThis[n] = v; id = v.id; }, take() { const v = globalThis[n]; globalThis[n] = null; id = 0; return v; },
            mix() { const v = globalThis[n]; delete globalThis[n]; globalThis[n] = v; }, look() { same('global', [globalThis[n]], [id]); }, end() { delete globalThis[n]; id = 0; },
        };
    },
    error() {
        let e = null, id = 0;
        return {
            size: 0,
            put(v) { e = rnd(2) ? Error('x', { cause: v }) : new AggregateError([v], 'x', { cause: v }); id = v.id; },
            take() { if (e === null) return; const v = e.cause; e = null; id = 0; return v; },
            mix() { if (e !== null) try { throw e; } catch (x) { e = x; } }, look() { if (e !== null) same('error', [e.cause], [id]); if (e instanceof AggregateError) same('error', e.errors, [id]); },
        };
    },
    class_() {
        let C = null, id = 0;
        return {
            size: 0,
            put(v) { C = class { static held = v; static #p = v; static p() { return this.#p; } m = v; }; id = v.id; },
            take() { if (C === null) return; const v = C.p(); C = null; id = 0; return v; },
            mix() { if (C !== null) { const B = C; C = class extends B { static p() { return B.p(); } }; if (rnd(5) === 0) this.take(); } },
            look() { if (C !== null) same('class', [C.held, C.p(), new C().m], [id, id, id]); },
        };
    },
};
if (typeof DisposableStack === 'function')
    kinds.disposable = () => {
        let s = new DisposableStack(), n = 0;
        return {
            get size() { return n; },
            put(v) { const id = v.id; s.adopt(v, x => arrive('disposable', x, id)); n++; },
            take() { if (n > 20) { s.dispose(); s = new DisposableStack(); n = 0; } }, mix() { s = s.move(); }, look() { },
        };
    };

const names = only ? only.split(',') : Object.keys(kinds);
const holder = () => { const kind = names[rnd(names.length)]; return { id: next++, kind, k: kinds[kind](), back: null }; };
const N = 260, table = Array.from({ length: N }, holder);
const registry = new FinalizationRegistry(h => { if (h.id !== h.twice) fail('registry', 'held', h.id, h.twice); });

function move(a, b) {
    const v = a.k.take();
    if (v === undefined || v === null) return;
    if (typeof v.id !== 'number') fail(a.kind, 'taken', typeof v.id, 'a number');
    moved++; sum = (sum + v.id) >>> 0;
    if (v.k) v.k.look();
    if (v.pad && (v.pad[0] !== v || v.pad[1].id !== v.id)) fail(a.kind, 'pad', v.pad[1].id, v.id);
    if (b.k.size < 40) b.k.put(v);
}
function step() {
    const i = rnd(N), a = table[i], b = table[rnd(N)];
    switch (rnd(12)) {
    case 0: case 1: if (b.k.size < 40) { const n = node(); n.back = rnd(3) ? null : a; b.k.put(n); } break;
    case 2: if (b.k.size < 40) b.k.put(a); break;                       // holders in holders, and rings of them
    case 3: case 4: case 5: move(a, b); break;
    case 6: case 7: a.k.mix(); break;
    case 8: a.k.look(); break;
    case 9: {                                                          // the holder goes, with all it holds
        const id = next++;
        if (rnd(2)) registry.register(a, { id, twice: id });
        if (rnd(3) === 0) a.back = a;
        a.k.end?.();
        table[i] = holder();
        break;
    }
    case 10: for (let n = rnd(60); n > 0; n--) { move(a, b); move(b, a); a.k.mix(); } break;
    default: for (let n = rnd(200); n > 0; n--) { const q = { id: 1, n, r: null }; q.r = [q]; } break;     // garbage in cycles, young
    }
}
let done = 0;
const count = Number(steps) || 20000;
function round() {
    try {
        for (let k = 0; k < 1000 && done < count; k++, done++) step();
        for (const h of table) h.k.look();
    } catch (e) { say(`FAILED after ${done} steps: ${e.message}`); throw e; }
    if (done < count) later(round); else later(() => say(`ok ${next} ${moved} ${sum}`));
}
const timer = globalThis.os?.setTimeout ?? globalThis.setTimeout, later = f => { timer ? timer(f, 0) : Promise.resolve().then(() => Promise.resolve()).then(f); };
round();
