var TRAIN = false;
var hits = 0;
var handler = { get: function (t, k, r) { hits++; if (k === '__raw') return t; if (k === '__ro') return t.ro; return Reflect.get(t, k, r); } };
function isRo(e) { return !(!e || !e.__ro); }
function raw(e) { var t = e && e.__raw; return t ? raw(t) : e; }
function val(o) { return o.v; }
function P(k) { this.k = k; } P.prototype = { get done() { return this.k > 2; }, constructor: P };
function fin(o) { return o.done; }
var plain = [{ v: 1, ro: true }, { v: 2 }, { a: 1, v: 3 }, { b: 1, v: 4 }, { c: 1, v: 5 }], px = plain.map(function (o) { return new Proxy(o, handler); }), pd = [new Proxy(new P(1), handler), new Proxy(new P(5), handler)];
function run(n) { var s = 0; for (var i = 0; i < n; i++) { var q = px[i % 5]; s += (isRo(q) ? 1 : 0) + (isRo(plain[i % 5]) ? 1 : 0) + raw(q).v + val(q) + val(plain[i % 5]) + (fin(pd[i & 1]) ? 1 : 0); } return s; }
var out = [], t = 0;
for (var r = 0; r < 300; r++) t += run(40);
out.push('train ' + t + ' ' + hits);
if (!TRAIN) (0, eval)(`
var attempt = function (g) { try { return String(g()); } catch (e) { return e.name + ':' + e.message.slice(0, 12); } }, log = [];
var p = new Proxy({ v: 9 }, { get: function (t, k, r) { log.push(String(k)); if (k === 'v') throw new RangeError('trap'); return undefined; } });
out.push(attempt(function () { return val(p); }) + ' ' + isRo(p) + ' ' + (raw(p) === p) + ' ' + log.join(','));
out.push('no trap ' + val(new Proxy({ v: 8 }, {})) + ' ' + isRo(new Proxy({ __ro: 1 }, {})));
var rv = Proxy.revocable({ v: 1 }, {}); rv.revoke(); out.push(attempt(function () { return val(rv.proxy); }) + ' ' + attempt(function () { return isRo(rv.proxy); }));
out.push('inherits ' + val(Object.create(new Proxy({ v: 'deep' }, handler))));
out.push('invariant ' + attempt(function () { return val(new Proxy(Object.freeze({ v: 1 }), { get: function () { return 2; } })); }));
out.push('objects ' + JSON.stringify(val(new Proxy({}, { get: function () { var j = []; for (var i = 0; i < 3000; i++) j[i % 50] = { i: i }; return { made: 'here' + j.length }; } }))));
out.push('prims ' + isRo(0) + isRo('str') + isRo(5) + ' ' + attempt(function () { return val(null); }) + ' ' + attempt(function () { return val(undefined); }) + ' ' + val('s') + val(3));
out.push('fn ' + val(new Proxy(function () {}, { get: function (t, k) { return 'f' + k; } })));
out.push('stack ' + attempt(function () { return fin(new Proxy(new P(3), { get: function (t, k, r) { return /fin/.test(new Error('x').stack) + ' ' + Reflect.get(t, k, r); } })); }));
Object.defineProperty(P.prototype, 'done', { get: function () { return 'new' + this.k; } }); out.push('getter ' + fin(pd[0]) + ' ' + fin(new P(4)));
handler.get = undefined; out.push('trapless ' + attempt(function () { return run(5); }));
`);
globalThis.result = out.join('\n');
