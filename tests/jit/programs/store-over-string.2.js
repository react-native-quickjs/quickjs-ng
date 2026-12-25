var TRAIN = true; 
function conv(a) { for (var i = 0, n = a.length; i < n; i++) a[i] = parseFloat(a[i] || 0); return a; }
function swap(a, log) { for (var i = 0; i < a.length; i++) { var old = a[i]; if (old.length) { a[i] = i; log.n = log.n + old.length; } } return a; }
function mk(n) { var a = []; for (var i = 0; i < n; i++) a.push('' + i * 1.5); return a; }
function sum(a) { var s = 0; for (var i = 0; i < a.length; i++) s += a[i]; return s; }
var out = [], t = 0, log = { n: 0 };
for (var r = 0; r < 500; r++) { t += sum(conv(mk(12))) + sum(swap(mk(12), log)); }
out.push('train ' + t + ' ' + log.n);
if (!TRAIN) (0, eval)(`
var junk = [], w = [], k; for (k = 0; k < 400; k++) w.push(conv(['1' + k, '2.5', { toString: function () { return '7'; } }, [k], null, undefined, '', 'x']));
for (k = 0; k < 30000; k++) junk[k % 99] = { s: 'j' + k };
out.push('mixed ' + w[7].join() + ' ' + w[399].join());
var shared = 'keep' + junk.length, held = [shared, shared, [shared]]; swap(held, log); for (k = 0; k < 30000; k++) junk[k % 99] = 'z' + k; out.push('held ' + shared + ' ' + JSON.stringify(held));
var hole = ['1', , '3']; Array.prototype[1] = '9'; out.push('hole ' + conv(hole).join() + ' ' + (1 in hole)); delete Array.prototype[1];
var fz = Object.freeze(['1', '2']); out.push('frozen ' + conv(fz).join());
out.push('after ' + sum(conv(mk(20))));
`);
globalThis.result = out.join('\n');
