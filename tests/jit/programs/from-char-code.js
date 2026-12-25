var TRAIN = false;
function text(a) { var s = ''; for (var i = 0; i < a.length; i++) s += String.fromCharCode(a[i]); return s; }
var a = [], out = [], t = 0;
for (var i = 0; i < 50; i++) a.push(40 + i);
for (var r = 0; r < 400; r++) t += text(a).length;
out.push('train ' + t + ' ' + text(a));
if (!TRAIN) (0, eval)(`
var codes = function (s) { var c = []; for (var i = 0; i < s.length; i++) c.push(s.charCodeAt(i)); return c.join(); }, attempt = function (g) { try { return codes(g()); } catch (e) { return e.name + ' ' + /text/.test(e.stack); } };
out.push(attempt(function () { return text([65.9, -1, 65601, 1e10, NaN, Infinity, -0, 4294967361]); }));
out.push(attempt(function () { return text(['66', '', 'x', ' 67 ', true, null, undefined]); }));
out.push(attempt(function () { return text([{ valueOf: function () { return 68; } }, [69]]); }));
out.push(attempt(function () { return text([65, Symbol('q')]); })); out.push(attempt(function () { return text([65, 10n]); }));
out.push(attempt(function () { return text([65, { valueOf: function () { throw new RangeError('v'); } }]); }));
var f = String.fromCharCode; String.fromCharCode = function (c) { return '<' + c + '>'; }; out.push(text([1, 2])); String.fromCharCode = f; out.push('after ' + text(a));
`);
globalThis.result = out.join('\n');
