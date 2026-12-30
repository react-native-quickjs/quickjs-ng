/* The calls that the engine's C code makes of functions: `arguments`, `this`, exceptions, nested calls and frames that are used again. */
import { assert } from "./assert.js";

const eq = (a, b, m) => assert(JSON.stringify(a), JSON.stringify(b), m);
const A = Array.from({ length: 200 }, (_, i) => i);
eq(A.map(function (a, b, c, d, e) { return [arguments.length, d, typeof this]; })[3], [3, null, 'undefined'], 'args');
eq(A.map(function (a) { 'use strict'; return this; }, 5)[199], 5, 'this');
eq(A.map(x => A.filter(y => y < x % 3).map(z => z + 1).reduce((s, v) => s + v, 0))[5], 3, 'nested');
let n = 0; try { A.forEach(x => { n++; if (x == 50) throw new Error('e'); }); } catch (e) { eq(e.message + n, 'e51', 'throw'); eq(/forEach/.test(e.stack), true, 'stack'); }
for (let r = 0; r < 300; r++) { try { A.map(x => { if (x == 7) null.f; return x; }); } catch { } }
eq(A.map(x => { let k = 0; try { if (x & 1) throw x; k = 1; } catch (e) { k = -e; } finally { k *= 2; } return k; }).slice(0, 4), [2, -2, 2, -6], 'try');
eq(A.map(x => { const o = []; for (const v of [x, x + 1]) { if (v > x) break; o.push(() => v); } return o[0](); })[9], 9, 'cells');
function rec(d) { return d ? [d].map(() => rec(d - 1))[0] + 1 : 0; } eq(rec(500), 500, 'rec');
let deep = 0; function inf() { deep++; [1].forEach(inf); } try { inf(); } catch (e) { eq(e instanceof RangeError, true, 'overflow'); } eq(deep > 1000, true, 'deep' + deep);
eq(A.slice().sort((a, b) => b - a)[0], 199, 'sort'); eq([3, 1, 2].sort(() => 0), [3, 1, 2], 'sort0');
eq('a1b2'.replace(/(\w)(\d)/g, (m, a, b, i, s) => b + a + i + s.length), '1a042b24', 'replace');
eq([..."abc"].find((v, i) => i == 1), 'b', 'find'); eq([, 1].findIndex(v => v === undefined), 0, 'findhole'); eq([1, 2, 3].findLast(v => v < 3), 2, 'findLast');
const M = new Map([[1, 2], [3, 4]]); let t = ''; M.forEach((v, k, m) => { t += v + k + m.size; if (k == 1) m.set(9, 9); }); eq(t, '51021', 'mapfe');
let L = A.slice(0, 5), q = []; L.forEach((v, i, a) => { q.push(v); if (i < 3) a.push(i); a.length = Math.min(a.length, 6); }); eq(q, [0, 1, 2, 3, 4], 'mutate');
function self(x) { return x > 3 ? self.apply(null, [x - 1]) + 1 : Reflect.apply(function () { return arguments.length; }, null, [1, 2]); } eq(self(8), 7, 'apply');
function writes(a, b) { a = b; b = arguments[0]; return [a, b]; } eq(writes.apply(null, [1, 2, 3]), [2, 1], 'writes'); eq([1, 2].map(writes)[1], [1, 2], 'mapwrites');
const gt = Function.prototype.call.bind(Array.prototype.slice); eq(gt([1, 2, 3], 1), [2, 3], 'uncurry'); eq(writes.bind(null)(4, 5), [5, 4], 'bound');
class P { #x = 1; get y() { return [1].map(() => this.#x)[0]; } } eq(new P().y, 1, 'getter');
eq([1, 2, 3].map(async x => x).length, 3, 'async'); function* g() { yield* [1, 2].map(x => x * 2); } eq([...g()], [2, 4], 'gen');
Promise.all(A.map(async x => { await null; return x; })).then(v => { eq(v.length, 200, 'all'); });
let big = []; for (let i = 0; i < 300; i++) { big = A.map(x => ({ x, big: i % 50 ? 0 : big })); } eq(big[7].x, 7, 'gc');
