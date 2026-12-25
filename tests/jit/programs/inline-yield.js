var TRAIN = false;
function V(x, y) { this.x = x; this.y = y; }
V.prototype.plus = function (o) { return new V(this.x + o.x, this.y + o.y); };
function len(v) { return v.x * v.x + v.y * v.y; }
function* walk(n, at, by) { var s = 'w'; for (var i = 0; i < n; i++) { at = at.plus(by); var q = i * 0.5; var got = yield at; if (got) s = s + got; q = q + len(at); by = new V(by.x, q % 7); } return s; }
function* map(it, fn) { for (var v of it) yield fn(v); }
function* safe(it, log) { for (var v of it) { var keep = { v: v }; try { var g = yield keep; if (g) log.push('got ' + g + ' ' + keep.v); } catch (e) { log.push('caught ' + e + ' ' + keep.v); yield keep; } finally { log.push('fin ' + keep.v); } } }
function total(it) { var s = 0; for (var v of it) s += typeof v === 'number' ? v : v.v !== undefined ? v.v : v.x + v.y; return s; }
var out = [], t = 0, log = [];
for (var r = 0; r < 400; r++) { t += total(walk(12, new V(1, 2), new V(0.5, 1))) + total(map([1, 2.5, 3], function (x) { return x * 2; })) + total(safe([1, 2, 3], log)); log.length = 0; }
out.push('train ' + t);
if (!TRAIN) (0, eval)(`
var attempt = function (g) { try { return JSON.stringify(g()); } catch (e) { return e.name + ':' + e.message; } };
var g = walk(3, new V(1, 1), new V(1, 0)); out.push([JSON.stringify(g.next()), JSON.stringify(g.next('A')), JSON.stringify(g.next('B')), JSON.stringify(g.next('C')), JSON.stringify(g.next())].join(' '));
g = walk(5, new V(1, 1), new V(1, 0)); g.next(); out.push(JSON.stringify(g.return({ r: 1 })) + JSON.stringify(g.next()));
g = walk(5, new V(1, 1), new V(1, 0)); g.next(); out.push(attempt(function () { return g.throw(new TypeError('in')); }) + JSON.stringify(g.next()));
g = safe([1, 2, 3], log = []); g.next(); g.next('x'); g.throw('T'); g.next(); out.push(JSON.stringify(g.return(9)) + ' ' + log.join());
var many = [], junk = []; for (var k = 0; k < 500; k++) { many.push(walk(50, new V('s' + k, k), new V(k * 0.5, 1)), map([{ v: k }, [k], 'str' + k], function (x) { return [x]; }), safe([{ k: k }], log = [])); }
var sum = ''; for (var j = 0; j < 6; j++) { for (k = 0; k < many.length; k++) { var n = many[k].next('p' + j); if (k % 299 === 0) sum += JSON.stringify(n.value === undefined ? null : n.value).slice(0, 40) + ';'; } for (k = 0; k < 30000; k++) junk[k % 200] = { a: 'j' + k, b: [k] }; }
out.push(sum);
many.length = 0; for (k = 0; k < 30000; k++) junk[k % 200] = { a: 'j' + k, b: [k] };
var self = {}; self.g = map([self, self], function (x) { return x; }); self.g.next(); self = null;
out.push('after ' + total(walk(12, new V(1, 2), new V(0.5, 1))) + ' ' + total(map(map([1, 2, 3], function (x) { return x + 0.5; }), function (x) { return x * 2; })));
`);
globalThis.result = out.join('\n');
