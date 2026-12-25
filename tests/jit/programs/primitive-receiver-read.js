var TRAIN = false;
var K = Symbol('adm'), hits = 0, h = { get: function (t, k, r) { hits++; return k === '__ro' ? true : Reflect.get(t, k, r); } };
function isRo(e) { return !(!e || !e.__ro); }
function adm(e) { return !!e && !!e[K]; }
function len(a) { return a.length; }
function last(a) { var n = len(a); return n > 0 ? a[n - 1] : -1; }
var px = new Proxy({ v: 1 }, h), pa = new Proxy([1, 2, 3], h), vs = [px, 5, 'str', true, 1.5, null, pa, undefined, 0, ''];
function run(n) { var s = 0; for (var i = 0; i < n; i++) { var v = vs[i % vs.length]; if (isRo(v)) s += 1; if (adm(v)) s += 10; s += last(pa) + len([1, i]); } return s; }
var out = [], t = 0;
for (var r = 0; r < 300; r++) t += run(48);
out.push('train ' + t + ' ' + hits);
if (!TRAIN) (0, eval)(`
'use strict'; var attempt = function (g) { try { return String(g()); } catch (e) { return e.name; } }, seen = [];
Object.defineProperty(Number.prototype, '__ro', { configurable: true, get: function () { 'use strict'; seen.push(typeof this + this); return this > 3; } }); out.push('number ' + isRo(5) + isRo(2) + isRo(1.5) + ' ' + seen.join());
String.prototype[K] = 'on strings'; out.push('string ' + adm('q') + adm('') + adm(5) + ' ' + run(48)); delete String.prototype[K]; delete Number.prototype.__ro; Boolean.prototype.__ro = 1; out.push('bool ' + isRo(true) + isRo(false)); delete Boolean.prototype.__ro;
out.push('objects ' + isRo({ v: 1 }) + isRo({ __ro: 1 }) + isRo([]) + isRo(function () {}) + adm({ [K]: 1 }) + adm([])); out.push('bigint ' + isRo(5n) + isRo(Symbol('z')) + adm(5n)); out.push('len ' + [len(new Proxy({ length: 'long' }, {})), len(new Proxy([], { get: function () { return 2.5; } })), len(new Proxy(function (a, b) {}, {})), len('four'), len({}), len({ length: 7 })].join(' '));
out.push('throws ' + attempt(function () { return len(new Proxy([], { get: function () { throw new RangeError('x'); } })); }) + ' ' + attempt(function () { return len(null); }) + ' ' + attempt(function () { return adm(new Proxy({}, { get: function () { throw new RangeError('x'); } })); }));
pa.push(9); out.push('grown ' + last(pa) + ' ' + len(pa)); var rv = Proxy.revocable([], {}); rv.revoke(); out.push('revoked ' + attempt(function () { return len(rv.proxy); })); out.push('after ' + run(24));
`);
globalThis.result = out.join('\n');
