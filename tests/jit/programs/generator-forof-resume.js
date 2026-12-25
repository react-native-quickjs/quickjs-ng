var TRAIN = false;
function* filt(data, fn) { let i = 0; for (let d of data) { if (!fn(d, i++)) continue; yield d; } }
function* nest(as, log) { for (let a of as) { try { for (let b of a) { let got = yield a.length * 100 + b; if (got) log.push('got ' + got); } } catch (e) { log.push('caught ' + e); yield -1; } finally { log.push('fin'); } } return 'end'; }
function* pairs(m) { for (const [k, v] of m) yield k + '=' + v; }
function sum(it) { let s = 0; for (const x of it) s += typeof x === 'number' ? x : x.length; return s; }
function even(x) { return (x & 1) === 0; }
var arr = []; for (var i = 0; i < 60; i++) arr.push(i);
var map = new Map([['a', 1], ['bb', 2], ['ccc', 'x']]), out = [], t = 0, log = [];
for (var r = 0; r < 300; r++) { t += sum(filt(filt(arr, even), even)) + sum(pairs(map)) + sum(nest([[1, 2], [3]], log)); if (r % 50 === 0) log = []; }
out.push('train ' + t + ' ' + log.length);
if (!TRAIN) (0, eval)(`
var closed = 0, src = function (n, bad) { var i = 0; return { [Symbol.iterator]: function () { return { next: function () { if (i === bad) throw new Error('src'); return { value: i, done: i++ >= n }; }, return: function (v) { closed++; return {}; } }; } }; };
var attempt = function (g) { try { return JSON.stringify(g()); } catch (e) { return e.name + ':' + e.message; } };
var g = filt(src(9), even); out.push([g.next().value, g.next().value, JSON.stringify(g.return(7)), JSON.stringify(g.next()), closed].join(' '));
g = filt(src(9), even); g.next(); out.push(attempt(function () { return g.throw(new Error('in')); }) + ' ' + closed + ' ' + JSON.stringify(g.next()));
g = filt(src(9), even); out.push('unstarted ' + JSON.stringify(g.return(3)) + ' ' + closed);
g = filt(src(9), function (x) { if (x === 3) throw new TypeError('pred'); return true; }); out.push([g.next().value, g.next().value, g.next().value, attempt(function () { return g.next(); }), closed].join(' '));
g = filt(src(9, 4), even); out.push(attempt(function () { return sum(g); }) + ' ' + closed);
for (var x of filt(src(9), even)) if (x === 4) break; out.push('break ' + closed);
log = []; g = nest([[1, 2], [3, 4], src(3)], log); out.push([g.next().value, g.next('A').value, g.throw('T').value, g.next('B').value, g.next('C').value].join(' ') + ' ' + log.join(','));
out.push(JSON.stringify(g.return('R')) + ' ' + log.join(',') + ' ' + JSON.stringify(g.next()));
g = nest([[1], [2]], log = []); var all = []; for (var n = g.next(); !n.done; n = g.next(all.length)) all.push(n.value); out.push(all.join(' ') + ' ' + n.value + ' ' + log.join(','));
var many = []; for (var k = 0; k < 400; k++) { many.push(filt([{ v: 'o' + k }, 'str' + k, k * 0.5, [k]], function () { return true; })); many[k].next(); } var junk = []; for (k = 0; k < 20000; k++) junk[k % 100] = { a: 'j' + k };
var j = ''; for (k = 0; k < 400; k += 57) j += many[k].next().value + '|' + many[k].next().value + '|' + many[k].next().value[0] + ' '; out.push(j);
g = filt([1, 2, 3], function (d) { if (d === 2) { try { g.next(); } catch (e) { out.push('running ' + e.name); } } return true; }); out.push('reenter ' + sum(g));
var AI = Object.getPrototypeOf([][Symbol.iterator]()), on = AI.next, calls = 0; AI.next = function () { calls++; return on.call(this); }; out.push('patched ' + sum(filt([1, 2, 3, 4], even)) + ' ' + calls); AI.next = on;
out.push('after ' + sum(filt(arr, even)));
`);
globalThis.result = out.join('\n');
