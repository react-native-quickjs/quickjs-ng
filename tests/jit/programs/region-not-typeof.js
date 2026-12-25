var TRAIN = false;
var K = Symbol('k'), vals = ['', 'x', K, {}, [], null, undefined, 0, -0, 1, NaN, 1.5, true, false, function () {}, 'yy'];
function not(v) { return !v; }
function isSym(v) { return 'symbol' === typeof v; }
function isFn(v) { return typeof v === 'function'; }
function isUn(v) { return typeof v === 'undefined'; }
function kind(v) { return typeof v; }
function run(a, n) { var s = 0; for (var i = 0; i < n; i++) { var v = a[i % a.length]; if (not(v)) s += 1; if (isSym(v)) s += 100; if (isFn(v)) s += 10000; if (isUn(v)) s += 1000000; if (kind(v) === 'object') s += 7; } return s; }
var out = [], t = 0;
for (var r = 0; r < 400; r++) t += run(vals, 64);
out.push('train ' + t);
if (!TRAIN) (0, eval)(`
var rope = ''; for (var i = 0; i < 400; i++) rope += 'pq'; var more = [10n, 0n, rope, rope + 'z', Object('s'), new Proxy(function () {}, {}), new Proxy({}, {}), class {}, /x/, new Date(0), Symbol.iterator, String.fromCharCode(0), '0', 'false', Infinity];
out.push('kinds ' + vals.concat(more).map(kind).join(' ')); out.push('nots ' + vals.concat(more).map(function (v) { return not(v) ? 1 : 0; }).join('')); out.push('syms ' + vals.concat(more).map(function (v) { return isSym(v) ? 1 : 0; }).join(''));
out.push('fns ' + vals.concat(more).map(function (v) { return (isFn(v) ? 1 : 0) + (isUn(v) ? 2 : 0); }).join('')); for (var j = 0; j < more.length; j++) out.push(j + ' ' + run([more[j], vals[j]], 40));
out.push('after ' + run(vals, 64));
`);
globalThis.result = out.join('\n');
