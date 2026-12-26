/* `{...x}` in literals of all kinds, and the rest of a destructured object: the result, its key order, its attributes, and every way to be something else. */
const out = [], show = o => JSON.stringify(o) + Object.keys(o).join('');
let h = 0; const mix = s => { for (let i = 0; i < s.length; i++) h = Math.imul(h, 31) + s.charCodeAt(i) | 0; };
const lits = [
    x => ({ ...x }), x => ({ ...x, d: 4 }), x => ({ ...x, b: 5 }), x => ({ z: 0, ...x }), x => ({ b: 0, ...x, a: 9 }), x => ({ ...x, ...{ q: 1, a: 2 } }),
    x => ({ a: 1, b: 2, ...x, c: 3, e: 4 }), x => { const { a, ...r } = x; return r; }, x => { const { a, b, ...r } = x; return { ...r, a }; },
    x => { const { nope, ...r } = x; return r; }, x => ({ ...x, f() { return 1; }, get g() { return 2; } }), x => ({ ...x, [x.a]: 3 }), x => ({ ...null, ...x, ...undefined, ...1 }),
];
const srcs = [{ a: 1, b: 2, c: 3 }, { b: 1, a: 'two', c: null }, { a: 1 }, {}, Object.freeze({ a: 1, b: { n: 1 } }), { get a() { return 7; }, b: 1 },
    Object.defineProperty({ a: 1, b: 2 }, 'hid', { value: 1 }), Object.create({ inherited: 1 }, { a: { value: 1, enumerable: true } }), [1, 2], 'str',
    { 1: 1, a: 2 }, Object.assign(Object.create(null), { a: 1, b: 2 }), { a: 1, b: 2, c: 3, d: 4, e: 5, f: 6, g: 7, h: 8, i: 9, j: 10 }, new Date(0), { a: undefined, [Symbol.iterator]: 1 }];
/* one source at a place, then the others at the same place */
for (const f of lits) { let r; for (let i = 0; i < 3000; i++) r = f(srcs[0]); mix(show(r)); r.new1 = 1; mix(show(r)); }
for (const f of lits) for (const s of srcs) { let r; for (let i = 0; i < 40; i++) r = f(s); mix(show(r)); }
/* a place of its own for each pair, always the same source */
for (let k = 0; k < srcs.length; k++) { const f = new Function('x', 'const { a, ...r } = x; return [{ ...x, d: 4, a: 5 }, { d: x, ...x }, r, { ...r, a, ...x }];'); let r; for (let i = 0; i < 1500; i++) r = f(srcs[k]);
    mix(r.map(o => k === 13 || k === 9 ? show(o) : Object.keys(o).join() + JSON.stringify(Object.getOwnPropertyDescriptors(o))).join()); }
out.push(h);
/* a reducer; the source changes shape, class and prototype on the way */
let st = { n: 0, s: 'a', l: [] };
function red(s, a) { switch (a) { case 0: return { ...s, n: s.n + 1 }; case 1: return { ...s, s: s.s.length > 9 ? '' : s.s + 'b' }; default: return { ...s, l: [...s.l.slice(-3), a] }; } }
for (let i = 0; i < 30000; i++) st = red(st, i % 3);
out.push(JSON.stringify(st));
function one(x) { return { ...x, d: 4 }; }
let c = 0; for (let i = 0; i < 5000; i++) c += one({ a: i, b: 1 }).a;
const o = { a: 1, b: 1 }; Object.setPrototypeOf(o, { p: 1 }); const r1 = one(o); out.push(c, 'p' in r1, Object.getPrototypeOf(r1) === Object.prototype);
const dt = new Date(5); Object.setPrototypeOf(dt, Object.prototype); dt.a = 1; dt.b = 2; out.push(show(one(dt)), show(one(new Proxy({ a: 3, b: 4 }, {}))));
/* a setter on Object.prototype is not called by a definition, and what is spread is not shared */
Object.defineProperty(Object.prototype, 'd', { set() { throw 1; }, get() { return 'proto'; }, configurable: true });
out.push(show(one({ a: 1, b: 2 }))); delete Object.prototype.d;
const src = { a: { x: 1 }, b: 2 }, cp = one(src); cp.b = 3; cp.a.x = 5; out.push(src.b, src.a.x);
/* objects that live long, made while the collector runs */
const keep = []; for (let i = 0; i < 40000; i++) { const t = { id: i, d: { i } }; const u = { ...t, e: [i] }; if (i % 100 === 0) keep.push(u); }
out.push(keep.reduce((s, u) => s + u.id + u.d.i + u.e[0] + Object.keys(u).length, 0));
(globalThis.print || console.log)(out.join(' '));
