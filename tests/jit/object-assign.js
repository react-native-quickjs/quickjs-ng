/* Object.assign into a literal: the result, its key order, and every way to be something else. */
const out = [], show = o => JSON.stringify(o) + Object.keys(o).join('');
let h = 0; const mix = s => { for (let i = 0; i < s.length; i++) h = Math.imul(h, 31) + s.charCodeAt(i) | 0; };
const fs = ['x', 'x, { d: 4 }', 'x, { b: 5, e: 6 }', '{ z: 0 }, x', 'x, x', 'x, { a: 1 }, x', 'null, x', 'x, undefined'].map(a => new Function('x', `const { assign } = Object; return [Object.assign({}, ${a}), assign({ b: 0, q: 1 }, ${a})];`));
const srcs = [{ a: 1, b: 2, c: 3 }, { b: 1, a: 'two' }, {}, Object.freeze({ a: 1, b: { n: 1 } }), { get a() { return 7; }, b: 1 }, Object.defineProperty({ a: 1 }, 'hid', { value: 1 }),
    [1, 2], 'str', { 1: 1, a: 2 }, Object.assign(Object.create(null), { a: 1 }), { a: undefined, [Symbol.iterator]: 1 }];
for (const f of fs) { let r; for (let i = 0; i < 2000; i++) r = f(srcs[0]); mix(r.map(show).join()); r[0].later = 1; mix(show(r[0])); for (const s of srcs) { for (let i = 0; i < 30; i++) r = f(s); mix(r.map(show).join()); } }
out.push(h);
/* a store finds a setter, a name that may not be written, and one that is only read; a literal's own names are not looked up */
function one(x) { return Object.assign({}, x, { d: 4 }); }
let c = 0; for (let i = 0; i < 6000; i++) c += one({ a: i, b: 1 }).a; out.push(c);
let set = 0; Object.defineProperty(Object.prototype, 'b', { set(v) { set += v; }, get() { return 'up'; }, configurable: true });
for (let i = 0; i < 3000; i++) c += one({ a: i, b: 1 }).a; out.push(set, show(one({ a: 1, b: 2 })), show({ ...{ a: 1, b: 2 } }), c); delete Object.prototype.b;
Object.defineProperty(Object.prototype, 'd', { value: 1, writable: false, configurable: true });
try { out.push(show(one({ a: 1, b: 2 }))); } catch (e) { out.push(e.name); } delete Object.prototype.d; out.push(show(one({ a: 1, b: 2 })));
/* the target is returned, also when it is something else, and Object.assign may be replaced */
const t = { k: 0 }; function into(t, x) { return Object.assign(t, x); } for (let i = 0; i < 3000; i++) into(t, { k: i, m: i }); out.push(show(t), into(t, null) === t);
function redux(s, a) { return a ? Object.assign({}, s, { n: s.n + 1 }) : s; } let s = { n: 0, list: [1] }; for (let i = 0; i < 30000; i++) s = redux(s, i % 3); out.push(show(s));
const was = Object.assign; Object.assign = () => 'mine'; out.push(one({ a: 1, b: 2 })); Object.assign = was; out.push(show(one({ a: 1, b: 2 })));
/* fields whose names are computed */
function mk(n, m) { let k = 0; const sym = Symbol(); return [class { [n[0]] = k; [n[1]] = k + 1; [m] = 'm'; [sym] = 5; get() { return this[sym]; } }, v => k = v]; }
const [A, setk] = mk(['x1', 'y2'], 'z3'); c = 0; for (let i = 0; i < 20000; i++) { setk(i & 7); const o = new A; c += o.x1 + o.y2 + o.get(); } out.push(c, show(new A));
for (const m of ['x1', '0', '__proto__', 'constructor']) { const [B] = mk(['p', 'q'], m); let o; for (let i = 0; i < 2000; i++) o = new B; out.push(show(o), Object.getPrototypeOf(o) === B.prototype); }
class Fz { constructor(o) { return o; } } class G extends Fz { ['g' + 1] = 1; } let bad = 0;
for (let i = 0; i < 3000; i++) { const o = {}; new G(o); bad += o.g1; } try { new G(Object.freeze({})); } catch (e) { out.push(e.name); } out.push(bad);
(globalThis.print || console.log)(out.join(' '));
