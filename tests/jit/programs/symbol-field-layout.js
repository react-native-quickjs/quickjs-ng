var TRAIN = false;
var K = Symbol('the admin key'), D = 'the admin';
function A(n) { this.name = n; this[K] = this; this.seen = 0; this.dirty = 1; }
A.prototype.read = function () { this.seen = this.seen + 1; return this.dirty + this.seen; };
A.prototype.admin = function () { return this[K].dirty; };
function H() { this.a = 1; Object.defineProperty(this, 'hid', { value: 4, writable: true, configurable: true, enumerable: false }); this.b = 2; }
H.prototype.sum = function () { return this.a + this.hid + this.b; };
function own(t, k) { return Reflect.ownKeys(t).length + (Reflect.has(t, k) ? 1 : 0); }
function run(as, hs, n) { var s = 0; for (var i = 0; i < n; i++) { var a = as[i % as.length]; s += a.read() + a.admin() + hs[i % hs.length].sum() + own(a, 'seen'); } return s; }
var as = [new A('x'), new A('y'), new A('z')], hs = [new H(), new H()], out = [], t = 0;
for (var r = 0; r < 300; r++) t += run(as, hs, 40);
out.push('train ' + t);
if (!TRAIN) (0, eval)(`
var attempt = function (g) { try { return String(g()); } catch (e) { return e.name; } };
var f = Object.create(A.prototype); f.name = 's'; f[D + ' key'] = f; f.seen = 10; f.dirty = 5; f[K] = as[0]; out.push('string key ' + run([f], hs, 5));
var g = Object.create(A.prototype); g.name = 's'; g[Symbol('the admin key')] = g; g.seen = 10; g.dirty = 5; out.push('other symbol ' + attempt(function () { return run([g], hs, 5); }));
as[1].extra = 1; out.push('grown ' + run(as, hs, 9)); delete as[2].seen; out.push('deleted ' + run(as, hs, 9));
Object.defineProperty(hs[0], 'hid', { get: function () { return 100; } }); out.push('getter ' + run(as, hs, 9));
Object.freeze(as[0]); out.push('frozen ' + run(as, hs, 9));
out.push('keys ' + Object.keys(new A('q')) + ' ' + Object.keys(new H()));
out.push('after ' + run([new A('p')], [new H()], 50));
`);
globalThis.result = out.join('\n');
