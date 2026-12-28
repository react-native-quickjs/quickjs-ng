// Maps and sets that are made from lists, constructors that are asked for their prototype, and own properties under symbols
let bad = 0;
const eq = (what, is, want) => { if (is !== want && !(is !== is && want !== want)) { bad++; if (bad < 20) console.log(`${what}: ${String(is)} instead of ${String(want)}`); } };
const list = (n, f) => Array.from({ length: n }, (_, i) => f(i));

function sets(a, times) { let s; for (let i = 0; i < times; i++) s = new Set(a); return s; }
function maps(a, times) { let s; for (let i = 0; i < times; i++) s = new Map(a); return s; }
for (const n of [0, 1, 3, 12, 13, 24, 25, 100, 767, 768, 769, 5000]) {
  const s = sets(list(n, (i) => i), 20), m = maps(list(n, (i) => ['k' + i, i]), 20), same = sets(list(n, (i) => i % 7), 20);
  eq('set ' + n, s.size, n);
  eq('map ' + n, m.size, n);
  eq('doubles ' + n, same.size, Math.min(n, 7));
  for (let i = 0; i < n; i += 1 + (n >> 5)) { eq('in set', s.has(i), true); eq('in map', m.get('k' + i), i); }
  eq('not in set', s.has(n), false);
  let k = 0; for (const x of s) eq('order', x, k++);
  s.add('more'); s.delete(0); m.set('more', 1); m.delete('k0');
  eq('after', s.size + m.size, 2 * (n + 1) - (n > 0 ? 2 : 0));
}
{
  const o = {}, y = Symbol(), s = sets([NaN, NaN, 0, -0, '1', 1, 1.5, 1n, 1n, o, o, y, null, undefined, true, 'ab' + 'c', 'abc'], 100);
  eq('kinds', s.size, 12);
  for (const k of [NaN, 0, -0, '1', 1, 1.5, 1n, o, y, null, undefined, true, 'abc']) eq('has', s.has(k), true);
  eq('no minus zero', Object.is([...s][1], 0), true);
  const m = maps([[o, 1], [o, 2], ['a', 3], ['a', 4]], 100);
  eq('last value wins', m.get(o) + m.get('a'), 6);
}
// the function that adds is asked for once, and may be anything
{
  let asked = 0;
  class S extends Set { get add() { asked++; super.add.call(this, 'first'); return super.add; } }
  const s = new S(list(30, (i) => i));
  eq('asked', asked, 1); eq('size', s.size, 31); eq('first', [...s][0], 'first'); eq('last', s.has(29), true);
  class C extends Map { set(k, v) { return super.set(k, v * 2); } }
  const m = new C(list(30, (i) => [i, i]));
  eq('own set', m.get(29), 58);
  for (const wrong of [[1], [[1, 2], 3], 5]) {
    let e; try { new Map(wrong); } catch (x) { e = x; }
    eq('refused', e instanceof TypeError, true);
  }
  let e; try { new WeakSet([{}, 1]); } catch (x) { e = x; }
  eq('refused weak', e instanceof TypeError, true);
}
// weak ones, iterators that outlive the use of the map, rings
{
  const keys = list(40, (i) => ({ i })), w = new WeakMap(keys.map((k) => [k, k.i])), ws = new WeakSet(keys);
  for (const k of keys) { eq('weak', w.get(k), k.i); eq('weak set', ws.has(k), true); }
  const its = list(50, (i) => new Map([[i, i], [i + 1, 0]]).entries());
  for (let i = 0; i < 2000; i++) { const m = new Map([[i, 0]]); m.set('self', m); m.it = m.values(); }
  if (globalThis.gc) gc();
  its.forEach((it, i) => eq('iterator', it.next().value[1], i));
}
// `prototype` of the engine's own constructors and of others, for every kind that is made
class E2 extends Error {} class M2 extends Map {} class D2 extends Date {} class P2 extends Promise {}
const makers = [[Error, () => new Error('x')], [E2, () => new E2('x')], [Map, () => new Map()], [M2, () => new M2()], [Set, () => new Set()], [WeakMap, () => new WeakMap()],
  [Date, () => new Date(0)], [D2, () => new D2(0)], [Promise, () => new Promise(() => {})], [P2, () => new P2(() => {})], [RegExp, () => new RegExp('a')],
  [Object, () => new Object()], [Array, () => new Array(3)], [Boolean, () => new Boolean(true)], [ArrayBuffer, () => new ArrayBuffer(4)], [TypeError, () => new TypeError('t')]];
for (let k = 0; k < 60; k++) {
  for (const [C, make] of makers) eq(C.name, Object.getPrototypeOf(make()), C.prototype);
  eq('other target', Object.getPrototypeOf(Reflect.construct(Map, [], Date)), Date.prototype);
  eq('plain by Object', Object.getPrototypeOf(Reflect.construct(Object, [], Map)), Map.prototype);
}

// own properties under symbols and names
const has = Function.prototype.call.bind(Object.prototype.hasOwnProperty), k1 = Symbol('k1'), k2 = Symbol.for('k2'), k3 = Symbol.iterator;
const objects = [{ [k1]: 1 }, { a: 1 }, { [k1]: 0, [k2]: undefined }, Object.create({ [k1]: 1 }), [1, 2], Object.assign([1], { [k2]: 1 }), Object.freeze({ [k1]: 1 }), Array.prototype,
  { get [k1]() { throw 1; } }, function () {}, Object.create(null)];
const want = objects.map((o) => [k1, k2, k3, 'a', 0].map((k) => Object.getOwnPropertyDescriptor(o, k) !== undefined));
function ask(o, k) { return o.hasOwnProperty === undefined ? has(o, k) : o.hasOwnProperty(k); }
for (let r = 0; r < 200; r++) {
  objects.forEach((o, i) => [k1, k2, k3, 'a', 0].forEach((k, j) => {
    eq('by bind ' + i + ' ' + j, has(o, k), want[i][j]);
    eq('by method ' + i + ' ' + j, ask(o, k), want[i][j]);
    eq('hasOwn ' + i + ' ' + j, Object.hasOwn(o, k), want[i][j]);
    eq('in ' + i + ' ' + j, k in o, Reflect.has(o, k));
  }));
}
{
  const seen = [], p = new Proxy({ [k1]: 1 }, { getOwnPropertyDescriptor(t, k) { seen.push(k); return Reflect.getOwnPropertyDescriptor(t, k); } });
  for (let i = 0; i < 50; i++) eq('proxy', has(p, k1), true);
  eq('proxy asked', seen.length, 50);
  eq('text', has('abc', 1) && has('abc', 'length') && !has('abc', k1), true);
  const o = { [k1]: 1 };
  for (let i = 0; i < 100; i++) { if (i & 1) o[k1] = 1; else delete o[k1]; eq('changing', has(o, k1), !!(i & 1)); }
}
console.log(bad === 0 ? 'new-collections: ok' : 'new-collections: ' + bad + ' wrong');
