'use strict';
// Lists of functions and of arguments that change while they are used. Each case first runs often enough to be compiled, then changes the ground
// at rounds that differ, and compares with an answer worked out without apply.
const say = typeof print === 'function' ? print : console.log;
let bad = 0;
const eq = (name, a, b) => { a = String(a); b = String(b); if (a !== b && bad++ < 20) say('WRONG ' + name + ': ' + a + ' for ' + b); };
const N = 12000, at = (i) => i > 3000 && i % 977 === 0;
const RA = Reflect.apply, uncurry = Function.prototype.bind.bind(Function.prototype.call), copy = (l) => { const r = []; for (let i = 0; i < l.length; i++) r[i] = l[i]; return r; };

{ // events.js: the loop reads handler.length each time; `once` takes itself out; copy on write while emitting
  class E { constructor() { this.l = []; } emit(x, ...args) { const h = this.l; for (let i = 0; i < h.length; ++i) RA(h[i], this, args); return h.length; } }
  const e = new E(); let log = [];
  const a = (v) => { log.push('a' + v); }, b = function (v, w) { log.push('b' + v + w + (this === e)); }, c = (...r) => { log.push('c' + r.length); };
  e.l = [a, b, c];
  for (let i = 0; i < N; i++) {
    log = []; let want = ['a' + i, 'b' + i + 'xtrue', 'c2'];
    if (at(i)) { const drop = (v) => { log.push('d' + v); e.l.splice(e.l.indexOf(drop), 1); }; e.l.splice(1, 0, drop); want = ['a' + i, 'd' + i, 'c2']; }   // after the splice b moved to the place of `drop` and is passed over
    else if (at(i + 1)) { const add = () => { log.push('+'); if (e.l.length < 6) e.l.push(() => { log.push('late'); }); }; e.l.push(add); want.push('+', 'late'); }
    else if (at(i + 2)) { const cut = () => { log.push('cut'); e.l.length = 1; }; e.l.unshift(cut); want = ['cut']; }
    e.emit('x', i, 'x'); eq('emit ' + i, log, want); e.l = [a, b, c];
  }
}
{ // a listener that replaces the whole list, throws, or emits again
  let log = '', depth = 0; const o = { l: null }, run = (...args) => { const l = o.l; for (let i = 0; i < l.length; i++) RA(l[i], o, args); };
  const p = (x) => { log += x; }, swap = () => { o.l = [p]; }, again = (x) => { if (depth < 2) { depth++; run(x + 1); depth--; } }, boom = () => { throw new Error('boom'); };
  for (let i = 0; i < N; i++) { log = ''; o.l = [p, p]; let want = '33'; if (at(i)) { o.l = [swap, p, p]; } else if (at(i + 1)) { o.l = [p, again]; want = '345'; } else if (at(i + 2)) { o.l = [p, boom, p]; want = '3!'; } try { run(3); } catch (e) { log += '!'; } eq('swap ' + i, log, want); if (at(i)) eq('swapped', o.l.length, 1); }
}
{ // the callee changes what it was given: rest list, arguments object, kept list
  const spoil = function (a, b) { a = 'q'; b = 'r'; return a + b; }, sloppy = new Function('a', 'b', 'arguments[0] = 7; arguments.length = 1; return a + "/" + b + "/" + arguments.length;');
  const keep = { args: [1, 2] }, shrink = (a, b) => { keep.args.length = 0; return a + b; }, grow = (a, b, c) => { keep.args.push(9); return a + ':' + b + ':' + c; };
  const f = (g, ...args) => { const r = RA(g, null, args); return r + '|' + args.join(); }, k = (g) => RA(g, keep, keep.args), s = (g) => g(...keep.args);
  for (let i = 0; i < N; i++) {
    eq('spoil', f(spoil, i, 2), 'qr|' + i + ',2'); eq('sloppy', f(sloppy, i, 2), '7/2/1|' + i + ',2');
    const g = i % 3 === 0 ? shrink : grow;
    keep.args = [i, 2]; eq('kept', k(g), g === shrink ? i + 2 : i + ':2:undefined'); eq('kept after', keep.args.length, g === shrink ? 0 : 3);
    keep.args = [i, 2]; eq('spread', s(g), g === shrink ? i + 2 : i + ':2:undefined');
    if (at(i)) { keep.args = [, 5]; eq('hole', k((a, b) => a + ':' + b), 'undefined:5'); keep.args = { length: 2, 0: 'x', 1: 'y' }; eq('like an array', k((a, b) => a + b), 'xy'); keep.args = new Uint8Array([3, 4]); eq('typed array', k((a, b) => a + b), 7); keep.args = [1.5, 'z', null]; eq('kinds', k((...r) => r.join()), '1.5,z,'); keep.args = []; eq('empty', k((...r) => r.length), 0); keep.args = Array(300).fill(1); eq('long', k((...r) => r.length), 300); }
  }
}
{ // the list changes its length or kind of element at one place
  const lists = [[1], [1, 2], [1, 2, 3], [], ['a', {}], [1.5], [undefined, null]], count = (...r) => r.length, sum = (a, b) => a + b, h = (l) => count(...l), m = (l) => RA(sum, null, l);
  for (let i = 0; i < N; i++) { const l = i < 6000 ? lists[1] : lists[i % 7]; eq('count', h(l), l.length); if (l.length === 2 && typeof l[0] === 'number') eq('sum', m(l), 3); }
}
{ // Array.prototype[Symbol.iterator] replaced: spread must see it, apply must not
  const g = (...r) => r.length, spread = (l) => g(...l), apply = (l) => RA(g, null, l), l = [1, 2]; for (let i = 0; i < N; i++) { spread(l); apply(l); }
  const old = Array.prototype[Symbol.iterator]; Array.prototype[Symbol.iterator] = function* () { yield 1; yield 2; yield 3; }; let x, y; try { x = spread(l); y = apply(l); } finally { Array.prototype[Symbol.iterator] = old; } eq('iterator', x, 3); eq('apply without it', y, 2);
}
{ // several functions at one place, builtins, bound ones, proxies, classes, things that cannot be called; apply replaced on one of them
  const o = { v: 1 }, fs = [function () { return this.v; }, () => 2, Math.max, function (a) { return a; }.bind(null, 4), new Proxy(function (a) { return a; }, {}), String.prototype.slice], th = [o, o, null, o, o, 'abcdef'];
  const args = [2, 5], want = [1, 2, 5, 4, 2, 'cde'], c1 = (f, t) => RA(f, t, args), c2 = (f, t) => f.apply(t, args), c3 = (f, t) => f.call(t, args[0], args[1]);
  for (let i = 0; i < N; i++) { const j = i < 5000 ? i & 3 : i % 6; eq('RA ' + j, c1(fs[j], th[j]), want[j]); eq('apply ' + j, c2(fs[j], th[j]), want[j]); eq('call ' + j, c3(fs[j], th[j]), want[j]); }
  for (const [n, f] of [['class', class {}], ['number', 5], ['undefined', undefined], ['object', {}]]) for (const c of [c1, c2, c3]) { let e; try { c(f, o); } catch (x) { e = x; } eq('cannot call ' + n, e instanceof TypeError, true); }
  const own = () => 1; own.apply = () => 'own'; own.call = () => 'own'; eq('own apply', c2(own, o), 'own'); eq('own call', c3(own, o), 'own'); eq('RA passes it', c1(own, o), 1);
}
{ // uncurried builtins on lists that change
  const slice = uncurry(Array.prototype.slice), push = uncurry(Array.prototype.push), shift = uncurry(Array.prototype.shift), q = []; let n = 0;
  for (let i = 0; i < N; i++) { push(q, i); if (i & 1) n += shift(q); if (at(i)) { const c = slice(q, 1); eq('slice', c.join(), copy(q).filter((_, k) => k > 0).join()); q.length = 0; q[2] = 5; eq('holes', slice(q).length + ':' + (0 in slice(q)), '3:false'); q.length = 0; } }
  class L extends Array {} const l = new L(1, 2, 3); eq('species', slice(l, 1) instanceof L, true); eq('arguments', (function () { return slice(arguments, 1).join(); })(1, 2, 3), '2,3');
}
{ // length and `in` of things whose shape changes under a warm place
  class FB extends Uint8Array {} const len = (o) => o.length, has = (o) => 'm' in o, off = (o) => o.byteOffset;
  const ab = new ArrayBuffer(16), all = [new FB(4), new Uint8Array(5), [1, 2], 'abc', new FB(ab, 8, 2), { length: 7 }, function (a, b) {}], want = [4, 5, 2, 3, 2, 7, 2];
  for (let i = 0; i < N; i++) { const j = i < 4000 ? 0 : i % 7; eq('length ' + j, len(all[j]), want[j]); }
  eq('no length', len({}), undefined); eq('offset', off(all[4]), 8);
  const own = new FB(3); Object.defineProperty(own, 'length', { value: 99 }); eq('own length', len(own), 99);
  Object.defineProperty(FB.prototype, 'length', { get() { return 42; }, configurable: true }); eq('getter in between', len(all[0]), 42); delete FB.prototype.length; eq('and gone', len(all[0]), 4);
  if (ArrayBuffer.prototype.transfer) { const u = new FB(8), b = u.buffer; for (let i = 0; i < 500; i++) len(u); b.transfer(); eq('detached', len(u) + ':' + off(u), '0:0'); }
  if (ArrayBuffer.prototype.resize) { const r = new ArrayBuffer(8, { maxByteLength: 32 }), u = new FB(r), f = new FB(r, 0, 8); eq('tracks', len(u), 8); r.resize(20); eq('grown', len(u), 20); r.resize(4); eq('too short', len(f), 0); r.resize(8); eq('back', len(f), 8); }
  class P {} class Q extends P {} const x = new Q(); for (let i = 0; i < N; i++) if (has(x)) eq('in', true, false); P.prototype.m = undefined; eq('in, added above', has(x), true); delete P.prototype.m; eq('in, gone', has(x), false); x.m = 1; eq('in, own', has(x), true); delete x.m; eq('in, own gone', has(x), false); eq('in, proxy', has(new Proxy({}, { has: () => true })), true); let e; try { has('s'); } catch (y) { e = y; } eq('in, string', e instanceof TypeError, true);
}
{ // views over a buffer: offsets, ends, errors, species
  class FB extends Uint8Array {} const ab = new ArrayBuffer(64), mk = (o, n) => new FB(ab, o, n), sub = (u, a, b) => u.subarray(a, b), u = new Uint8Array(ab), f = new FB(ab);
  for (let i = 0; i < N; i++) { const o = i & 31, v = mk(o, 16), w = sub(i & 1 ? u : f, o, o + 4); if (v.byteOffset !== o || v.length !== 16 || w.length !== 4 || w.byteOffset !== o || (w instanceof FB) !== !(i & 1)) eq('view ' + i, w.byteOffset, o); }
  eq('from the end', sub(u, -4).byteOffset, 60); eq('crossed', sub(u, 9, 3).length, 0); eq('no length', mk(8).length, 56); eq('of a view', sub(sub(u, 8, 40), 4, 6).byteOffset, 12);
  for (const [o, n] of [[60, 16], [-1, 1], [65, 0], [0, -1]]) { let e; try { mk(o, n); } catch (x) { e = x; } eq('range ' + o + ',' + n, e instanceof RangeError, true); }
  Object.defineProperty(u, 'constructor', { value: { [Symbol.species]: FB } }); eq('own species', sub(u, 0, 2) instanceof FB, true);
}
if (bad !== 0) throw new Error(bad + ' wrong');
