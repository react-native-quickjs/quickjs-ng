var TRAIN = false;
var K = Symbol('admin'), I = Symbol.iterator;
function isObj(o) { return o !== null && typeof o === 'object'; }
function adm(o) { return !!isObj(o) && !!o[K]; }
function get(o, k) { return o[k]; }
function A(n) { this.n = n; this[K] = { id: n }; }
function B(n) { this.p = 1; this.q = 2; this.n = n; this[K] = n; }
function C() { this.z = 0; } C.prototype[K] = 'proto';
function G(n) { this.g = n; } Object.defineProperty(G.prototype, K, { configurable: true, get: function () { return this.g; } });
var hits = 0, h = { get: function (t, k, r) { hits++; return Reflect.get(t, k, r); } };
var os = [new A(1), new B(2), new C(), new G(3), { v: 1 }, new Proxy(new A(4), h), new Proxy({}, h), [1, 2], null, 7, 'str'];
function run(n) { var s = 0; for (var i = 0; i < n; i++) { var o = os[i % os.length]; s += adm(o) ? 1 : 0; if (isObj(o)) { var x = get(o, K); s += x === undefined ? 0 : 2; s += get(o, I) === undefined ? 0 : 5; } } return s; }
var out = [], t = 0;
for (var r = 0; r < 300; r++) t += run(55);
out.push('train ' + t + ' ' + hits);
if (!TRAIN) (0, eval)(`
var attempt = function (g) { try { return String(g()); } catch (e) { return e.name + ':' + e.message; } }, show = function (x) { return typeof x === 'object' ? JSON.stringify(x) : String(x); };
out.push('values ' + os.slice(0, 8).map(function (o) { return show(get(o, K)); }).join(' '));
out.push('keys ' + get(os[0], 'n') + get(os[1], 'q') + get(os[7], 1) + get(os[7], 'length') + get(os[7], -1) + get('str', 1) + get('str', 'length') + get(os[0], Symbol('admin')));
out.push('null ' + attempt(function () { return get(null, K); }) + ' ' + attempt(function () { return get(undefined, K); }) + ' ' + show(get(5, K)) + ' ' + typeof get('s', I));
G.prototype.extra = 1; Object.defineProperty(G.prototype, K, { configurable: true, get: function () { throw new RangeError('stop'); } }); out.push('throws ' + attempt(function () { return get(os[3], K); }) + ' ' + attempt(function () { return adm(os[3]); }));
delete os[0][K]; out.push('deleted ' + show(get(os[0], K)) + ' ' + adm(os[0])); A.prototype[K] = 'late'; out.push('late ' + get(os[0], K) + ' ' + adm(os[0]));
Object.defineProperty(os[1], K, { get: function () { return 'own getter'; } }); out.push('own ' + get(os[1], K)); C.prototype[K] = 0; out.push('changed ' + get(os[2], K) + ' ' + adm(os[2]));
os[4][K] = 'added'; out.push('added ' + get(os[4], K));
h.get = function (t, k) { var j = []; for (var i = 0; i < 3000; i++) j[i % 50] = { i: i }; return { made: typeof k }; }; out.push('trap ' + show(get(os[5], K)) + ' ' + show(get(os[6], K)));
var rv = Proxy.revocable({}, {}); rv.revoke(); out.push('revoked ' + attempt(function () { return get(rv.proxy, K); })); out.push('oddkey ' + get({ '[object Object]': 6 }, {}) + get({ 'true': 7 }, true) + get({ 'null': 8 }, null));
`);
globalThis.result = out.join('\n');
