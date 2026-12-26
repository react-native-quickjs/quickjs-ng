/* Arrays taken apart, walked while they are not in memory, the pairs of Maps and Sets, names computed in literals; and what must be seen of it. */
const out = [], show = o => JSON.stringify(o) + Object.keys(o).join('');
function swap(a, b) { [a, b] = [b, a]; return a * 10 + b; }
function rot(a, b, c) { [a, b, c] = [b, c, a]; [a, , b = 7] = [c, b]; return a * 100 + b * 10 + c; }
function two(p) { const [a, b] = p; return a + b; }
function dflt(p) { const [a, b = 5, ...r] = p; return a + b + r.length; }
function lit(x) { let s = 0; for (const y of [x, 2, 3]) s += y; for (const [k, v] of [[1, x], [2, 3]]) s += k * v; return s; }
function brk(x) { for (const y of [1, x, 3]) if (y === x) return y; return 0; }
let s = 0; for (let i = 0; i < 20000; i++) s = (s + swap(i, 1) + rot(i, 2, 3) + two([i, 1]) + dflt([i]) + dflt([i, 1, 2, 3]) + lit(i & 7) + brk(i)) % 1000003; out.push(s);
const arr = [1, 2]; for (let i = 0; i < 20000; i++) s = (s + two(arr) + dflt(arr)) % 1000003; out.push(s);
/* others at the same place: a short one, holes, another shape, a subclass, strings, iterators, nothing to iterate */
class Sub extends Array {} const m = /(\d)(\d)/.exec('12'), named = [3, 4]; named.x = 1;
for (const p of [[1], [], [, 2], named, Sub.of(5, 6), 'ab', new Set([7, 8]), new Map([[1, 2], [3, 4]]), m]) for (let i = 0; i < 400; i++) { const r = [String(two(p)), String(dflt(p))]; if (i === 399) out.push(r.join('/')); }
for (const p of [null, undefined, 5, {}]) try { two(p); } catch (e) { out.push(e.name); }
/* Map and Set pairs: the array that is kept is a new one each time; the map changes on the way; the loop ends early */
const map = new Map(Array.from({ length: 50 }, (_, i) => [i, { v: i }])), set = new Set(map.keys()); set.add('q');
function pairs(m) { let r = 0; for (const [k, v] of m) r += k + v.v; return r; }
function keep(m) { const l = []; for (const e of m) { e.push('n'); l.push(e); } return l; }
function setp(x) { let r = ''; for (const [a, b] of x.entries()) r += a === b ? 1 : 0; return r.length; }
for (let i = 0; i < 600; i++) s = (s + pairs(map) + setp(set)) % 1000003; out.push(s);
let l; for (let i = 0; i < 300; i++) l = keep(map); out.push(l.length, l[0] !== l[1], JSON.stringify(l[49]), map.size);
function drop(m) { let r = 0; for (const [k, v] of m) { r += v; m.delete(k); if (k < 5) m.set(k + 100, v); if (r > 500) break; } return r + m.size; }
for (let i = 0; i < 500; i++) s += drop(new Map(Array.from({ length: 20 }, (_, i) => [i, i]))); out.push(s);
function both(m) { let r = 0; for (const [k, v] of m) r += k + v; return r; }
for (let i = 0; i < 600; i++) s += both(new Map([[1, 2], [3, 4]])); for (let i = 0; i < 600; i++) s += both([[1, 2], [3, 4]]) + both(new Set([[1, 2]])); out.push(s);
let live = 0; const big = new Map(); for (let i = 0; i < 3000; i++) big.set({ i }, [i]); for (let k = 0; k < 20; k++) for (const [a, b] of big) { const t = { a, b: { c: a.i } }; live += t.b.c + b[0]; } out.push(live);
/* `return` of the array iterator, put there in the middle and at the start; the array iterator changed */
const AI = Object.getPrototypeOf([][Symbol.iterator]()); let rets = 0;
function early(p, f) { for (const x of p) { f(); if (x === 2) break; } }
for (let i = 0; i < 3000; i++) early([1, 2, 3], () => 0); early([1, 2, 3], () => { AI.return = () => { rets++; return {}; }; }); out.push(rets);
early([1, 2, 3], () => 0); { const [a] = [1, 2]; } [s] = [5, 6]; out.push(rets, swap(1, 2)); delete AI.return;
const next = AI.next; let steps = 0; AI.next = function () { steps++; return next.call(this); }; out.push(swap(1, 2), two([1, 2]), lit(1), steps); AI.next = next; out.push(swap(3, 4));
/* computed names: always the same, others, symbols, numbers, `__proto__`, a name with side effects */
const key = 'key', sym = Symbol(); function comp(v) { return { [key]: v, [sym]: 1, a: 2, [`x${1}`]: 3 }; } function dyn(k, v) { return { a: 0, [k]: v, z: 1 }; }
for (let i = 0; i < 5000; i++) s += comp(i).key + dyn('k' + (i & 1), i).z; out.push(s, show(comp(1)), comp(1)[sym]);
for (const k of ['a', 'z', 1, '1', '__proto__', sym, null, 1.5, { toString() { return 'obj'; } }]) { let o; for (let i = 0; i < 300; i++) o = dyn(k, 9); out.push(show(o), Object.getPrototypeOf(o) === Object.prototype); }
function reducer(st, id) { return { ...st, [id]: (st[id] || 0) + 1 }; } let st = { a: 0 }; for (let i = 0; i < 20000; i++) st = reducer(st, 'abc'[i % 3]); out.push(show(st));
function rest({ a, ...r }) { return r; } for (let i = 0; i < 5000; i++) s += rest({ a: 1, b: i, c: 3 }).b; out.push(s, show(rest({ a: 1, b: 2, c: 3 })), show(rest({ c: 1, a: 2 })));
(globalThis.print || console.log)(out.join(' '));
