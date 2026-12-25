var TRAIN = true; 
function a1(x) { return x + 1; } function a2(x) { return x + 2; } function a3(x) { return x + 3; } function a4(x) { return x + 4; }
function hot(x) { return (x & 1) === 0 ? x : -1; }
function site(f, x) { return f(x); }
function loop(f, n) { var s = 0; for (var i = 0; i < n; i++) s += site(f, i); return s; }
var out = [], t = 0;
t += loop(a1, 5) + loop(a2, 5) + loop(a3, 5) + loop(a4, 5);
for (var r = 0; r < 300; r++) t += loop(hot, 100);
out.push('train ' + t);
if (!TRAIN) (0, eval)(`
var attempt = function (g) { try { return String(g()); } catch (e) { return e.name; } };
out.push('hot ' + loop(hot, 50)); out.push('old ' + loop(a1, 9) + ' ' + loop(a4, 9));
out.push('new ' + loop(function (x) { return x * 3; }, 9)); out.push('closure ' + loop((function (k) { return function (x) { return x + k; }; })(7), 9));
out.push('builtin ' + loop(Math.sqrt, 9)); out.push('bound ' + loop(hot.bind(null, 4), 9)); out.push('proxy ' + loop(new Proxy(hot, {}), 9));
out.push('string ' + site(hot, '6') + ' ' + site(hot, 'x') + ' ' + site(hot)); out.push('object ' + site(hot, { valueOf: function () { return 8; } }));
out.push('nofn ' + attempt(function () { return site(5, 1); }) + ' ' + attempt(function () { return site(null, 1); }));
out.push('throws ' + attempt(function () { return loop(function () { throw new RangeError('x'); }, 3); })); out.push('symbol ' + attempt(function () { return site(hot, Symbol('q')); }));
out.push('after ' + loop(hot, 60));
`);
globalThis.result = out.join('\n');
