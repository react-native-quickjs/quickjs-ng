var TRAIN = false;
var END = {}, NIL = { toString: function () { return 'nil'; } };
function isEnd(v) { return v == END; } function notNil(v) { return v != NIL; }
var vs = [1, 'a', END, 2.5, {}, 'str', [1], 7, 'nil', '[object Object]'], out = [], t = 0;
function run(n) { var c = 0; for (var i = 0; i < n; i++) { var v = vs[i % vs.length]; if (isEnd(v)) c++; if (notNil(v)) c += 2; } return c; }
for (var r = 0; r < 400; r++) t += run(50);
out.push('train ' + t);
if (!TRAIN) (0, eval)(`
var attempt = function (g) { try { return String(g()); } catch (e) { return e.message; } };
out.push([null, undefined, true, 0, '', NaN, 10n].map(function (v) { return isEnd(v) + '/' + notNil(v); }).join());
var n = 0; END.valueOf = function () { n++; var j = []; for (var k = 0; k < 500; k++) j.push({ a: 'x' + k }); return 7; }; out.push('converted ' + run(50) + ' ' + n + ' ' + isEnd('7'));
END.valueOf = function () { throw new Error('conv'); }; out.push(attempt(function () { return isEnd(1); }) + ' ' + isEnd(END) + ' ' + isEnd({}));
out.push(attempt(function () { return isEnd(Symbol('q')); })); delete END.valueOf; out.push('after ' + run(50));
`);
globalThis.result = out.join('\n');
