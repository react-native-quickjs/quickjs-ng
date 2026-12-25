var TRAIN = true; 
class M {
  constructor(n) { this.n = n; this.sum = 0; this.log = null; }
  // the calls under test: a function handed in, called through `call`, from a compiled loop
  each(f) { for (let i = 0; i < this.n; i++) for (let j = 0; j < 2; j++) this.sum = (this.sum * 31 + f.call(this, i, j)) | 0; return this.sum; }
  last(f) { let r; for (let i = 0; i < this.n; i++) r = f.call(this, i, this); return r; }
  none(f) { let r; for (let i = 0; i < this.n; i++) r = f.call(); return r; }
}
const out = [];
let h = 0; const mix = (v) => { h = (h * 31 + v) | 0; };
const fs = [function (i, j) { return i * 3 + j + this.n; }, function (i, j) { return arguments.length + i - j; }, (i, j) => i ^ j,
  function (i, j, k) { return k === undefined ? i + j : -1; }, function (i, j = 5) { return i * j; }, function (...a) { return a.length + a[0]; }];
for (let i = 0; i < 3000; i++) [i].forEach((v) => {
  const m = new M(3 + v % 3);
  mix(m.each(fs[v % 6])); mix(m.last(fs[(v >> 1) % 6]) | 0); mix(m.none(function () { return this === undefined || this === globalThis ? 1 : 2; }));
});
out.push(h);
if (!TRAIN) {
  const show = (r) => r === null || typeof r !== 'object' && typeof r !== 'function' ? typeof r + ' ' + String(r) : r instanceof M ? 'M' + r.n : Object.prototype.toString.call(r);
  const names = (e) => String(e.stack).split('\n').map((l) => (/at (\S+)/.exec(l) || [0, ''])[1]).filter((n) => n).join(' < ');
  const run = (what, f) => { for (const w of ['each', 'last', 'none']) { const m = new M(4); let r; try { r = show(m[w](f)); } catch (e) { r = (e && e.name) + ' ' + (e && e.message) + ' ' + names(e); } out.push(what + ' ' + w + ' ' + r + ' ' + m.sum); } };
  fs.forEach((f, k) => run('plain' + k, f));
  run('strict this', function () { 'use strict'; return typeof this; });
  run('sloppy this', Function('return typeof this'));
  run('throws', function thrower(i) { if (i === 2 || i === undefined) throw new RangeError('at ' + i); return i; });
  run('null', null); run('number', 5); run('object', { call: 3 });
  run('own call', { call(t, i) { return i === undefined ? -7 : i * 100; } });
  const g = function () { return 1; }; g.call = function (t, i) { return 1000 + (i | 0); }; run('replaced call', g);
  run('builtin', Math.max); run('builtin2', String.prototype.charAt); run('bound', function (i, j) { return this.q + (i | 0); }.bind({ q: 9 }));
  run('proxy', new Proxy(function (i) { return i | 0; }, { apply(t, th, a) { return a.length * 10; } }));
  run('class', class K { constructor() { this.a = 1; } }); run('derived', class L extends M {});
  run('generator', function* (i) { yield i; }); run('async', async function (i) { return i; });
  run('call itself', Function.prototype.call); run('apply', Function.prototype.apply);
  run('replaces', function (i) { this && this.n && (this.sum += 5); return i === undefined ? 0 : i; });
  run('changes args', function (i, j) { i = 7; j = 8; arguments[0] = 9; return i + j; });
  // recursion through the site ends as it does in the interpreter: with a RangeError or InternalError, and the program goes on
  const m = new M(1); let depth = 0; const rec = function () { depth++; return m.each(rec); };
  let kind; try { m.each(rec); } catch (e) { kind = e instanceof Error; } out.push('deep ' + kind + ' ' + (depth > 50));
  run('after', fs[0]);
  // a `call` that is replaced on the prototype is the one that runs
  const real = Function.prototype.call; Function.prototype.call = function (t, i) { return 77; };
  const r1 = new M(2).each(fs[0]); Function.prototype.call = real; out.push(r1, new M(2).each(fs[0]));
}
globalThis.result = out.join('\n');
