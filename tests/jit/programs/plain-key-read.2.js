var TRAIN = true; 
var K = Symbol('k'), names = ['alpha', 'beta', 'gamma', 'delta'], map = Object.create(null), low = { alpha: 1, 7: 'seven' };
map.alpha = true; map.gamma = 3; map[K] = 'sym'; map[5] = 'five';
function has(m, k) { return !!m[k]; }
function read(m, k) { return m[k]; }
function key(i) { return names[i & 3].slice(0, 2) + names[i & 3].slice(2); }
function run(m, n) { var s = 0; for (var i = 0; i < n; i++) { var k = (i & 7) === 7 ? K : (i & 15) === 6 ? String(i % 9) : key(i); if (has(m, k)) s += 1; if (read(m, k) === undefined) s += 100; } return s; }
var out = [], t = 0;
for (var r = 0; r < 300; r++) t += run(map, 48) + run(low, 16);
out.push('train ' + t);
if (!TRAIN) (0, eval)(`
var attempt = function (g) { try { return String(g()); } catch (e) { return e.name; } };
out.push('values ' + [read(map, key(0)), read(map, key(1)), read(map, key(2)), read(map, K), read(map, '' + 5), read(low, String(7)), read(low, 'to' + 'String') === Object.prototype.toString].join(' '));
var kid = Object.create(map); kid.beta = 'own'; out.push('chain ' + read(kid, key(0)) + read(kid, key(1)) + read(kid, K) + read(kid, '' + 5));
Object.defineProperty(map, 'delta', { configurable: true, get: function () { return 'got' + (this === kid); } }); out.push('getter ' + read(map, key(3)) + ' ' + read(kid, key(3)));
delete map.alpha; out.push('deleted ' + read(map, key(0)) + ' ' + read(kid, key(0)) + ' ' + run(map, 40)); map.alpha = ''; out.push('empty ' + has(map, key(0)));
out.push('proxy ' + read(new Proxy(map, { get: function (t, k) { return typeof k + String(k); } }), key(2)) + ' ' + has(new Proxy({}, {}), key(2)));
out.push('array ' + read([4, 5, 6], String(1)) + read([4, 5], 'len' + 'gth') + read([4], K) + read(new Uint8Array([9]), String(0)) + ' ' + read(new Uint8Array(1), '-' + '0'));
out.push('string ' + read('xyz', String(1)) + read('xyz', 'len' + 'gth')); out.push('null ' + attempt(function () { return read(null, key(0)); }) + attempt(function () { return read(undefined, K); }));
out.push('proto ' + (read({}, '__pro' + 'to__') === Object.prototype) + ' ' + read(map, '__pro' + 'to__')); out.push('ns ' + read(Math, 'P' + 'I') + ' ' + read(globalThis, 'NaN'.slice(0)));
var rope = ''; for (var i = 0; i < 300; i++) rope += 'ab'; var ro = {}; ro[rope] = 'rope'; out.push('rope ' + read(ro, rope) + ' ' + read(ro, rope + 'c')); out.push('odd ' + read({ 'null': 1 }, null) + read({ '1.5': 2 }, 1.5) + read({ '-1': 3 }, -1));
out.push('after ' + run(map, 60));
`);
globalThis.result = out.join('\n');
